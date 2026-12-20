"""M0 release-baseline harness for Clubmoss.

The harness invokes the actual release ``clubmoss.exe`` as fresh child processes.  It stages two
byte-identical copies (A/A control), collects separate cold and warm scenarios, measures process
wall time with QueryPerformanceCounter around CreateProcessW/WaitForSingleObject, reads peak
working set while the process handle is valid, and keeps every raw sample and raw report.

Python 3.12 standard library only (Windows ctypes for process APIs).  See ``README.md`` for the
protocol, cache-state wording, stage boundaries, and the condition for later optimization work.
"""

from __future__ import annotations

import argparse
import copy
import ctypes
import datetime as _datetime
import hashlib
import json
import math
import os
import platform
import re
import shutil
import statistics
import subprocess
import sys
import tomllib
from pathlib import Path
from typing import Any, Iterable, Sequence


PROTOCOL_NAME = "clubmoss-m0-release-aa-v1"
PAIR_ROUNDS = 5
PAIRS_PER_ROUND = 5
SAMPLES_PER_SIDE_PER_SCENARIO = PAIR_ROUNDS * PAIRS_PER_ROUND
PROBE_ROUNDS = 7
PROBE_WARMUP_RUNS = 1
WARMUP_ROUNDS = 2
SEED = 0
BUDGET = 4800
TOP_K = 5
DEFAULT_FLAW_PENALTY = 0.01
ENGINE_EXPECTED = {
    "population_size": 16,
    "max_epochs": 1000,
    "epoch_stagnation_limit": 1000,
    "max_restarts": 0,
}
CORE_STAGE_FIELDS = (
    "validation_problem_ms",
    "calibration_ms",
    "baseline_ms",
    "search_ms",
    "ranking_finalization_ms",
)
CLI_REPORT_TIMING_FIELDS = CORE_STAGE_FIELDS + ("total_ms", "cli_elapsed_ms")
PROBE_STAGE_ORDER = (
    "args_parse_ms",
    "input_read_ms",
    "input_hash_ms",
    "toml_parse_ms",
    "decode_ms",
    "core_run_ms",
    "report_build_ms",
    "report_write_ms",
    "probe_internal_total_ms",
    "residual_ms",
)
FIXED_FEATURES_SHA256 = "a7be8e942c08410ac6457ffdac4236793fcc26b1d7bf090c07b33c284b2ebd41"
PARALLEL_ENV_VARS = (
    "OMP_NUM_THREADS",
    "OMP_THREAD_LIMIT",
    "OMP_DYNAMIC",
    "MKL_NUM_THREADS",
    "MKL_DYNAMIC",
    "OPENBLAS_NUM_THREADS",
    "BLIS_NUM_THREADS",
    "VECLIB_MAXIMUM_THREADS",
    "NUMEXPR_NUM_THREADS",
    "RAYON_NUM_THREADS",
    "XMAKE_JOBS",
    "NUMBER_OF_PROCESSORS",
)


def protocol_description() -> dict[str, Any]:
    return {
        "name": PROTOCOL_NAME,
        "pair_rounds": PAIR_ROUNDS,
        "pairs_per_round": PAIRS_PER_ROUND,
        "timed_samples_per_side_per_scenario": SAMPLES_PER_SIDE_PER_SCENARIO,
        "total_timed_cli_samples": 4 * SAMPLES_PER_SIDE_PER_SCENARIO,
        "probe_rounds": PROBE_ROUNDS,
        "probe_warmup_runs": PROBE_WARMUP_RUNS,
        "cli_warmup_rounds": WARMUP_ROUNDS,
        "cli_warmup_runs_per_side": WARMUP_ROUNDS,
        "order_rule": "A-first when (round + pair_in_round) is even, B-first otherwise",
        "quantile_method": "R-7 linear interpolation at h = (n-1)*p",
        "mad_definition": "unscaled median absolute deviation from the sample median",
        "primary_metric": (
            "parent-measured process wall time, QueryPerformanceCounter immediately before "
            "CreateProcessW to immediately after WaitForSingleObject returns"
        ),
        "peak_memory": "Win32 GetProcessMemoryInfo(PeakWorkingSetSize) on the process handle after exit",
        "cold": (
            "fresh CLI process with no warmup or prior same-case invocation; collected as the first "
            "benchmark block after the release tests; OS file/loader caches are NOT flushed and are "
            "not claimed cold after the first samples"
        ),
        "warm": (
            "fresh CLI processes for the same binary and inputs after untimed warmup runs "
            "(2 per A/B copy, alternating order); OS caches are not flushed"
        ),
        "os_cache_flushed": False,
        "semantic_digest": (
            "SHA-256 of canonical JSON of the parsed report after removing inputs.config_path, "
            "inputs.features_path and the complete [timings] table"
        ),
        "search_params": {
            "seed": SEED,
            "evaluation_budget": BUDGET,
            "top_k": TOP_K,
            "flaw_penalty": DEFAULT_FLAW_PENALTY,
            "flaw_penalty_source": "default",
            "time_limit_ms": 0,
            "time_limit_ms_source": "default",
        },
    }


# ---------------------------------------------------------------------------------------------
# Pure statistics, canonicalization, and validation helpers
# ---------------------------------------------------------------------------------------------


def quantile(values: Sequence[float], probability: float) -> float:
    """R-7 linear-interpolation quantile (the NumPy default, Hyndman-Fan type 7)."""
    ordered = sorted(float(value) for value in values)
    if not ordered:
        raise ValueError("quantile requires at least one value")
    if not 0.0 <= probability <= 1.0:
        raise ValueError("probability must be within [0, 1]")
    position = (len(ordered) - 1) * probability
    lower = math.floor(position)
    upper = math.ceil(position)
    if lower == upper:
        return ordered[lower]
    fraction = position - lower
    return ordered[lower] + (ordered[upper] - ordered[lower]) * fraction


def summarize(values: Iterable[float], unit: str = "ms") -> dict[str, Any]:
    data = [float(value) for value in values]
    if not data:
        raise ValueError("cannot summarize an empty sample set")
    q1 = quantile(data, 0.25)
    median = quantile(data, 0.5)
    q3 = quantile(data, 0.75)
    deviations = [abs(value - median) for value in data]
    return {
        "n": len(data),
        f"median_{unit}": median,
        f"q1_{unit}": q1,
        f"q3_{unit}": q3,
        f"iqr_{unit}": q3 - q1,
        f"min_{unit}": min(data),
        f"max_{unit}": max(data),
        f"mad_{unit}": statistics.median(deviations),
        f"mean_{unit}": statistics.fmean(data),
    }


def paired_change_stats(pairs: Sequence[tuple[float, float]]) -> dict[str, Any]:
    """Paired ``(A-B)/A`` percentages for adjacent A/B timings."""
    if not pairs:
        raise ValueError("paired change requires at least one pair")
    changes: list[float] = []
    a_faster = 0
    b_faster = 0
    ties = 0
    for a_ms, b_ms in pairs:
        if a_ms <= 0.0:
            raise ValueError("A timing must be positive")
        changes.append((a_ms - b_ms) / a_ms * 100.0)
        if a_ms < b_ms:
            a_faster += 1
        elif b_ms < a_ms:
            b_faster += 1
        else:
            ties += 1
    stats = summarize(changes, "percent")
    return {
        "n": len(changes),
        "changes_percent": changes,
        "median_percent": stats["median_percent"],
        "q1_percent": stats["q1_percent"],
        "q3_percent": stats["q3_percent"],
        "iqr_percent": stats["iqr_percent"],
        "min_percent": stats["min_percent"],
        "max_percent": stats["max_percent"],
        "mad_percent": stats["mad_percent"],
        "mean_percent": stats["mean_percent"],
        "a_faster": a_faster,
        "b_faster": b_faster,
        "ties": ties,
        "abs_ge_3_percent_count": sum(1 for change in changes if abs(change) >= 3.0),
    }


def canonical_json(value: Any) -> str:
    return json.dumps(value, sort_keys=True, separators=(",", ":"), ensure_ascii=False, allow_nan=False)


def semantic_payload(report: dict[str, Any]) -> dict[str, Any]:
    """Remove only volatile input paths and timings; everything else is semantic."""
    payload = copy.deepcopy(report)
    payload.pop("timings", None)
    inputs = payload.get("inputs")
    if isinstance(inputs, dict):
        inputs.pop("config_path", None)
        inputs.pop("features_path", None)
    return payload


def semantic_digest(report: dict[str, Any]) -> str:
    return hashlib.sha256(canonical_json(semantic_payload(report)).encode("utf-8")).hexdigest()


def summarize_features(features: dict[str, Any]) -> dict[str, Any]:
    summary: dict[str, Any] = {}
    for language in ("chinese", "english"):
        language_tables = features.get(language)
        if not isinstance(language_tables, dict):
            raise ValueError(f"features are missing language {language!r}")
        summary[language] = {}
        for table in ("char_counts", "pair_counts", "bigram_counts", "trigram_counts"):
            table_value = language_tables.get(table)
            if not isinstance(table_value, dict):
                raise ValueError(f"features are missing {language}.{table}")
            entries = table_value.get("entries")
            if not isinstance(entries, list):
                raise ValueError(f"features are missing {language}.{table}.entries")
            total = table_value.get("total_occurrences")
            retained = table_value.get("retained_occurrences")
            if not isinstance(total, int) or isinstance(total, bool) or not isinstance(retained, int) or isinstance(retained, bool):
                raise ValueError(f"features are missing integer occurrence totals for {language}.{table}")
            sum_of_counts = sum(int(entry["count"]) for entry in entries)
            if sum_of_counts != retained:
                raise ValueError(
                    f"{language}.{table}: sum of entry counts {sum_of_counts} != retained_occurrences {retained}"
                )
            summary[language][table] = {
                "entries": len(entries),
                "total_occurrences": total,
                "retained_occurrences": retained,
                "sum_of_counts": sum_of_counts,
            }
    return summary


def parse_engine_section(config_text: str) -> dict[str, int]:
    """Read the integer [engine] values without requiring strict TOML 1.0 inline tables.

    The repository's own TOML reader accepts multiline inline tables in the example config;
    Python 3.12's strict tomllib does not.  Raw config bytes remain the authoritative input.
    """
    match = re.search(r"(?ms)^\[engine\][ \t]*\n(.*?)(?=^\[|\Z)", config_text)
    if not match:
        raise ValueError("benchmark config has no [engine] section")
    values: dict[str, int] = {}
    for raw_line in match.group(1).splitlines():
        line = raw_line.split("#", 1)[0].strip()
        if not line:
            continue
        key_value = re.fullmatch(r"([A-Za-z_][A-Za-z0-9_]*)[ \t]*=[ \t]*([0-9]+)", line)
        if not key_value:
            raise ValueError(f"unexpected [engine] line: {raw_line!r}")
        values[key_value.group(1)] = int(key_value.group(2))
    return values


def validate_benchmark_config(engine: dict[str, Any]) -> None:
    if engine != ENGINE_EXPECTED:
        raise ValueError(f"unexpected [engine] in benchmark config: {engine!r}")


def build_schedule(scenario: str) -> list[dict[str, Any]]:
    """Return the 50-process schedule: 5 rounds x 5 adjacent pairs x 2 sides."""
    schedule: list[dict[str, Any]] = []
    sequence = 0
    for round_index in range(PAIR_ROUNDS):
        for pair_index in range(PAIRS_PER_ROUND):
            first_a = (round_index + pair_index) % 2 == 0
            order = "A-first" if first_a else "B-first"
            sides = ("A", "B") if first_a else ("B", "A")
            pair_id = f"{scenario}-r{round_index:02d}-p{pair_index:02d}"
            for position_in_pair, side in enumerate(sides, start=1):
                schedule.append(
                    {
                        "sample_id": f"{pair_id}-{side}",
                        "scenario": scenario,
                        "side": side,
                        "copy": side,
                        "round": round_index,
                        "pair_in_round": pair_index,
                        "logical_pair": pair_index,
                        "pair_id": pair_id,
                        "order": order,
                        "position_in_pair": position_in_pair,
                        "sequence": sequence,
                    }
                )
                sequence += 1
    return schedule


def validate_report(
    report: dict[str, Any],
    *,
    config_sha256: str,
    features_sha256: str,
    config_arg: str,
    features_arg: str,
) -> None:
    def fail(message: str) -> None:
        raise ValueError(f"report invariant failed: {message}")

    if report.get("format_version") != 1:
        fail("format_version is not 1")
    inputs = report.get("inputs")
    if not isinstance(inputs, dict):
        fail("missing [inputs]")
    if inputs.get("config_sha256") != config_sha256:
        fail("config_sha256 differs from the raw config file")
    if inputs.get("features_sha256") != features_sha256:
        fail("features_sha256 differs from the raw features file")
    if inputs.get("config_path") != config_arg:
        fail(f"config_path {inputs.get('config_path')!r} != {config_arg!r}")
    if inputs.get("features_path") != features_arg:
        fail(f"features_path {inputs.get('features_path')!r} != {features_arg!r}")

    search = report.get("search")
    if not isinstance(search, dict):
        fail("missing [search]")
    expected_search: dict[str, Any] = {
        "seed": str(SEED),
        "seed_source": "command-line",
        "evaluation_budget": BUDGET,
        "evaluation_budget_source": "command-line",
        "top_k": TOP_K,
        "top_k_source": "command-line",
        "flaw_penalty": DEFAULT_FLAW_PENALTY,
        "flaw_penalty_source": "default",
        "time_limit_ms": 0,
        "time_limit_ms_source": "default",
    }
    for key, expected in expected_search.items():
        actual = search.get(key)
        if isinstance(expected, float):
            if isinstance(actual, bool) or not isinstance(actual, (int, float)) or abs(actual - expected) > 1e-12:
                fail(f"search.{key}: {actual!r} != {expected!r}")
        elif actual != expected:
            fail(f"search.{key}: {actual!r} != {expected!r}")

    config_engine = report.get("config", {}).get("engine")
    if config_engine != ENGINE_EXPECTED:
        fail(f"config.engine: {config_engine!r} != {ENGINE_EXPECTED!r}")

    summary = report.get("summary")
    if not isinstance(summary, dict):
        fail("missing [summary]")
    if summary.get("stop_reason") != "budget_exhausted":
        fail(f"stop_reason is {summary.get('stop_reason')!r}, expected budget_exhausted")
    if summary.get("requested_k") != TOP_K:
        fail(f"requested_k is {summary.get('requested_k')!r}")
    if summary.get("feasible_count") != TOP_K:
        fail(f"feasible_count is {summary.get('feasible_count')!r}, expected {TOP_K}")
    evaluations = report.get("evaluations")
    if not isinstance(evaluations, dict):
        fail("missing [evaluations]")
    if evaluations.get("search") != BUDGET:
        fail(f"evaluations.search is {evaluations.get('search')!r}, expected full budget {BUDGET}")
    calibration = report.get("calibration")
    if not isinstance(calibration, dict):
        fail("missing [calibration]")
    if evaluations.get("calibration") != calibration.get("evaluations_used"):
        fail("evaluations.calibration differs from calibration.evaluations_used")
    if (
        summary.get("archive_inserted_count", -1) + summary.get("archive_duplicate_count", -1)
        != evaluations.get("search")
    ):
        fail("archive inserted + duplicate does not equal search evaluations")

    timings = report.get("timings")
    if not isinstance(timings, dict):
        fail("missing [timings]")
    for field in CLI_REPORT_TIMING_FIELDS:
        value = timings.get(field)
        if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value) or value < 0.0:
            fail(f"timings.{field} is not a finite non-negative number: {value!r}")
    core_sum = sum(float(timings[field]) for field in CORE_STAGE_FIELDS)
    if abs(core_sum - float(timings["total_ms"])) > max(1e-6, abs(float(timings["total_ms"])) * 1e-12):
        fail(f"core stages sum to {core_sum}, total_ms is {timings['total_ms']}")

    baseline = report.get("baseline")
    candidates = report.get("candidates")
    if not isinstance(baseline, dict):
        fail("missing [baseline]")
    if not isinstance(candidates, list) or len(candidates) != TOP_K:
        fail(f"expected {TOP_K} candidates, got {len(candidates) if isinstance(candidates, list) else candidates!r}")
    ranks = [candidate.get("rank") for candidate in candidates]
    if any(not isinstance(rank, int) or isinstance(rank, bool) for rank in ranks):
        fail(f"candidate ranks are not integers: {ranks!r}")
    if ranks != sorted(ranks) or len(set(ranks)) != len(ranks):
        fail(f"candidate ranks are not strictly increasing in report order: {ranks!r}")
    for candidate in candidates:
        if candidate.get("feasible") is not True:
            fail(f"candidate rank {candidate.get('rank')} is not feasible")


def probe_stages(probe: dict[str, Any]) -> dict[str, float]:
    stages = {
        "args_parse_ms": float(probe["arg_parse_ms"]),
        "input_read_ms": float(probe["config_read_ms"]) + float(probe["features_read_ms"]),
        "input_hash_ms": float(probe["config_hash_ms"]) + float(probe["features_hash_ms"]),
        "toml_parse_ms": float(probe["config_parse_ms"]) + float(probe["features_parse_ms"]),
        "decode_ms": float(probe["config_decode_ms"]) + float(probe["features_decode_ms"]),
        "core_run_ms": float(probe["run_call_ms"]),
        "report_build_ms": float(probe["report_build_ms"]),
        "report_write_ms": float(probe["report_write_ms"]),
    }
    accounted = math.fsum(stages.values())
    stages["probe_internal_total_ms"] = float(probe["probe_total_ms"])
    stages["residual_ms"] = float(probe["probe_total_ms"]) - accounted
    return stages


# ---------------------------------------------------------------------------------------------
# Small utilities
# ---------------------------------------------------------------------------------------------


_ANSI = re.compile(r"\x1b\[[0-9;?]*[ -/]*[@-~]")


def strip_ansi(text: str) -> str:
    return _ANSI.sub("", text)


def decode_text(data: bytes) -> str:
    for encoding in ("utf-8-sig", "utf-8"):
        try:
            return data.decode(encoding)
        except UnicodeDecodeError:
            pass
    try:
        return data.decode("mbcs")
    except (LookupError, UnicodeDecodeError):
        return data.decode("latin-1", errors="replace")


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def utc_now() -> str:
    return _datetime.datetime.now(_datetime.timezone.utc).isoformat(timespec="seconds").replace("+00:00", "Z")


def relative_arg(path: Path, cwd: Path) -> str:
    try:
        return os.path.relpath(path, cwd)
    except ValueError:
        return str(path)


def dict_without_keys(mapping: dict[str, Any], keys: Iterable[str]) -> dict[str, Any]:
    return {key: value for key, value in mapping.items() if key not in set(keys)}


def decode_json(data: bytes | str) -> Any:
    text = data if isinstance(data, str) else decode_text(data)
    return json.loads(text)


def md_cell(value: Any) -> str:
    return str(value).replace("|", "\\|").replace("\n", "<br>")


def md_table(headers: Sequence[str], rows: Sequence[Sequence[Any]]) -> list[str]:
    lines = ["| " + " | ".join(headers) + " |", "|" + "|".join("---" for _ in headers) + "|"]
    for row in rows:
        lines.append("| " + " | ".join(md_cell(cell) for cell in row) + " |")
    return lines


# ---------------------------------------------------------------------------------------------
# Python subprocess helpers for environment facts
# ---------------------------------------------------------------------------------------------


def run_capture(command: Sequence[str], *, cwd: Path | None = None, timeout: float = 30.0) -> dict[str, Any]:
    try:
        completed = subprocess.run(
            list(command),
            cwd=str(cwd) if cwd is not None else None,
            stdin=subprocess.DEVNULL,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            timeout=timeout,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
            check=False,
        )
        return {
            "command": list(command),
            "returncode": completed.returncode,
            "stdout": strip_ansi(decode_text(completed.stdout)).strip(),
            "stderr": strip_ansi(decode_text(completed.stderr)).strip(),
        }
    except (OSError, subprocess.TimeoutExpired) as error:
        return {"command": list(command), "returncode": None, "stdout": "", "stderr": str(error)}


def capture_git(cwd: Path) -> dict[str, Any]:
    def git(*arguments: str) -> dict[str, Any]:
        return run_capture(["git", "-C", str(cwd), *arguments])

    head = git("rev-parse", "HEAD")
    branch = git("branch", "--show-current")
    describe = git("describe", "--always", "--dirty")
    log = git("log", "-1", "--format=%H%n%cI%n%s")
    status_tracked = git("status", "--porcelain=v1", "--untracked-files=no")
    status_all = git("status", "--porcelain=v1")
    diff_stat = git("diff", "--stat")
    diff_cached_stat = git("diff", "--cached", "--stat")
    log_lines = log["stdout"].splitlines()
    return {
        "head": head["stdout"] if head["returncode"] == 0 else None,
        "branch": branch["stdout"] if branch["returncode"] == 0 else None,
        "describe": describe["stdout"] if describe["returncode"] == 0 else None,
        "commit_time": log_lines[1] if len(log_lines) > 1 else None,
        "subject": log_lines[2] if len(log_lines) > 2 else None,
        "status_tracked": status_tracked["stdout"] if status_tracked["returncode"] == 0 else None,
        "status_all": status_all["stdout"] if status_all["returncode"] == 0 else None,
        "diff_stat": diff_stat["stdout"] if diff_stat["returncode"] == 0 else None,
        "diff_cached_stat": diff_cached_stat["stdout"] if diff_cached_stat["returncode"] == 0 else None,
        "commands": {
            "head": head,
            "branch": branch,
            "status_tracked": status_tracked,
            "status_all": status_all,
            "diff_stat": diff_stat,
            "diff_cached_stat": diff_cached_stat,
        },
    }


def _read_registry(subkey: str, names: Sequence[str]) -> dict[str, Any]:
    values: dict[str, Any] = {}
    if os.name != "nt":
        return {"available": False, "values": values}
    try:
        import winreg  # type: ignore[import-not-found]

        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, subkey) as key:
            for name in names:
                try:
                    value, _kind = winreg.QueryValueEx(key, name)
                    values[name] = value
                except OSError:
                    values[name] = None
        return {"available": True, "values": values}
    except (OSError, ImportError) as error:
        return {"available": False, "values": values, "error": str(error)}


def _read_registry_value(subkey: str, name: str) -> Any:
    return _read_registry(subkey, [name])["values"].get(name)


def capture_cim_facts() -> dict[str, Any]:
    executable = shutil.which("powershell.exe") or shutil.which("pwsh")
    if not executable:
        return {"available": False, "error": "powershell.exe/pwsh not found"}
    script = (
        "[Console]::OutputEncoding=[System.Text.Encoding]::UTF8;"
        "$cpu=Get-CimInstance Win32_Processor | Select-Object Name,NumberOfCores,NumberOfLogicalProcessors,MaxClockSpeed,Manufacturer;"
        "$os=Get-CimInstance Win32_OperatingSystem | Select-Object Caption,Version,BuildNumber,OSArchitecture;"
        "$cs=Get-CimInstance Win32_ComputerSystem | Select-Object TotalPhysicalMemory,NumberOfLogicalProcessors,NumberOfProcessors;"
        "$b=Get-CimInstance Win32_Battery -ErrorAction SilentlyContinue | Select-Object Name,BatteryStatus,EstimatedChargeRemaining;"
        "[pscustomobject]@{cpu=@($cpu);os=$os;computer_system=$cs;battery=@($b)} | ConvertTo-Json -Depth 5 -Compress"
    )
    command = [executable, "-NoLogo", "-NoProfile", "-NonInteractive", "-Command", script]
    result = run_capture(command, timeout=60.0)
    payload: Any = None
    error = None
    if result["returncode"] == 0 and result["stdout"]:
        try:
            payload = json.loads(result["stdout"])
        except json.JSONDecodeError as decode_error:
            error = f"{decode_error}: {result['stdout'][:300]}"
    else:
        error = result["stderr"] or f"exit code {result['returncode']}"
    return {"available": payload is not None, "command": result["command"], "returncode": result["returncode"], "data": payload, "error": error}


def _as_list(value: Any) -> list[Any]:
    if value is None:
        return []
    if isinstance(value, list):
        return value
    return [value]


def capture_power() -> dict[str, Any]:
    powercfg = run_capture(["powercfg", "/getactivescheme"], timeout=20.0)
    raw_text = (powercfg["stdout"] + "\n" + powercfg["stderr"]).strip()
    match = re.search(r"[0-9a-fA-F]{8}-[0-9a-fA-F-]{27}", raw_text)
    scheme = {
        "guid": match.group(0) if match else None,
        "raw": raw_text,
        "returncode": powercfg["returncode"],
    }
    registry_guid = _read_registry_value(
        r"SYSTEM\CurrentControlSet\Control\Power\User\PowerSchemes", "ActivePowerScheme"
    )
    ac_line_status = None
    battery_flag = None
    battery_life_percent = None
    if os.name == "nt":
        try:
            status = SYSTEM_POWER_STATUS()
            if kernel32.GetSystemPowerStatus(ctypes.byref(status)):
                ac_line_status = int(status.ACLineStatus)
                battery_flag = int(status.BatteryFlag)
                battery_life_percent = int(status.BatteryLifePercent)
        except Exception as error:  # pragma: no cover - only an environment metadata gap
            scheme["get_system_power_status_error"] = str(error)
    return {
        "scheme": scheme,
        "active_power_scheme_registry": registry_guid,
        "ac_line_status": ac_line_status,
        "ac_online": None if ac_line_status is None else ac_line_status == 1,
        "battery_flag": battery_flag,
        "battery_life_percent": battery_life_percent,
    }


def capture_affinity() -> dict[str, Any]:
    if os.name != "nt":
        return {"available": False}
    process_mask = ctypes.c_size_t()
    system_mask = ctypes.c_size_t()
    ok = kernel32.GetProcessAffinityMask(kernel32.GetCurrentProcess(), ctypes.byref(process_mask), ctypes.byref(system_mask))
    if not ok:
        return {"available": False, "error": f"GetProcessAffinityMask failed: {ctypes.get_last_error()}"}
    return {
        "available": True,
        "process_mask": int(process_mask.value),
        "process_mask_hex": hex(int(process_mask.value)),
        "system_mask": int(system_mask.value),
        "system_mask_hex": hex(int(system_mask.value)),
    }


def capture_memory_status() -> dict[str, Any]:
    if os.name != "nt":
        return {"available": False}
    status = MEMORYSTATUSEX()
    status.dwLength = ctypes.sizeof(MEMORYSTATUSEX)
    if not kernel32.GlobalMemoryStatusEx(ctypes.byref(status)):
        return {"available": False, "error": f"GlobalMemoryStatusEx failed: {ctypes.get_last_error()}"}
    return {
        "available": True,
        "memory_load_percent": int(status.dwMemoryLoad),
        "total_physical_bytes": int(status.ullTotalPhys),
        "available_physical_bytes": int(status.ullAvailPhys),
        "total_pagefile_bytes": int(status.ullTotalPageFile),
        "available_pagefile_bytes": int(status.ullAvailPageFile),
    }


def capture_os_cpu_environment(cwd: Path) -> dict[str, Any]:
    cim = capture_cim_facts()
    cim_data = cim.get("data") if isinstance(cim.get("data"), dict) else {}
    cim_cpu = _as_list(cim_data.get("cpu"))
    cim_os = cim_data.get("os") if isinstance(cim_data.get("os"), dict) else {}
    cim_computer = cim_data.get("computer_system") if isinstance(cim_data.get("computer_system"), dict) else {}

    registry_cpu = _read_registry(
        r"HARDWARE\DESCRIPTION\System\CentralProcessor\0",
        ["ProcessorNameString", "Identifier", "VendorIdentifier", "~MHz"],
    )
    registry_os = _read_registry(
        r"SOFTWARE\Microsoft\Windows NT\CurrentVersion",
        ["ProductName", "DisplayVersion", "CurrentBuild", "UBR", "EditionID", "BuildLabEx", "InstallationType"],
    )
    windows_version = sys.getwindowsversion() if os.name == "nt" else None
    logical_fallback = os.cpu_count()
    physical_cores = None
    logical_cores = logical_fallback
    max_clock_mhz = None
    manufacturer = None
    cpu_name = registry_cpu["values"].get("ProcessorNameString") or platform.processor() or None
    if cim_cpu:
        try:
            physical_cores = sum(int(row.get("NumberOfCores", 0)) for row in cim_cpu if isinstance(row, dict))
            logical_cores = sum(int(row.get("NumberOfLogicalProcessors", 0)) for row in cim_cpu if isinstance(row, dict))
            clock_values = [int(row.get("MaxClockSpeed", 0)) for row in cim_cpu if isinstance(row, dict)]
            max_clock_mhz = max(clock_values) if clock_values else None
            manufacturers = sorted({str(row.get("Manufacturer")) for row in cim_cpu if isinstance(row, dict) and row.get("Manufacturer")})
            manufacturer = ", ".join(manufacturers) if manufacturers else None
            cim_names = [str(row.get("Name")) for row in cim_cpu if isinstance(row, dict) and row.get("Name")]
            if cim_names:
                cpu_name = " / ".join(cim_names)
        except (TypeError, ValueError):
            pass

    windows_tuple: dict[str, Any] | None = None
    if windows_version is not None:
        windows_tuple = {
            "major": int(windows_version.major),
            "minor": int(windows_version.minor),
            "build": int(windows_version.build),
            "platform": int(windows_version.platform),
            "service_pack": windows_version.service_pack,
            "service_pack_major": int(windows_version.service_pack_major),
            "service_pack_minor": int(windows_version.service_pack_minor),
            "suite_mask": int(windows_version.suite_mask),
            "product_type": int(windows_version.product_type),
        }
    return {
        "os": {
            "platform": platform.platform(),
            "system": platform.system(),
            "release": platform.release(),
            "version": platform.version(),
            "win32_ver": list(platform.win32_ver()),
            "windows_version": windows_tuple,
            "registry": registry_os,
            "cim": cim_os,
        },
        "cpu": {
            "name": cpu_name,
            "physical_cores": physical_cores,
            "logical_cores": logical_cores,
            "os_cpu_count": logical_fallback,
            "max_clock_mhz": max_clock_mhz,
            "manufacturer": manufacturer,
            "registry": registry_cpu,
            "cim_rows": cim_cpu,
        },
        "memory": capture_memory_status(),
        "computer_system": cim_computer,
        "cim": {
            "available": cim["available"],
            "returncode": cim["returncode"],
            "error": cim["error"],
            "command": cim["command"],
            "battery": _as_list(cim_data.get("battery")),
        },
        "parallel_environment": {name: os.environ.get(name) for name in PARALLEL_ENV_VARS},
        "cwd": str(cwd),
    }


# ---------------------------------------------------------------------------------------------
# Windows process measurement (ctypes)
# ---------------------------------------------------------------------------------------------


if os.name == "nt":
    import msvcrt

    from ctypes import wintypes

    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    psapi = ctypes.WinDLL("psapi", use_last_error=True)

    class STARTUPINFOW(ctypes.Structure):
        _fields_ = [
            ("cb", wintypes.DWORD),
            ("lpReserved", wintypes.LPWSTR),
            ("lpDesktop", wintypes.LPWSTR),
            ("lpTitle", wintypes.LPWSTR),
            ("dwX", wintypes.DWORD),
            ("dwY", wintypes.DWORD),
            ("dwXSize", wintypes.DWORD),
            ("dwYSize", wintypes.DWORD),
            ("dwXCountChars", wintypes.DWORD),
            ("dwYCountChars", wintypes.DWORD),
            ("dwFillAttribute", wintypes.DWORD),
            ("dwFlags", wintypes.DWORD),
            ("wShowWindow", wintypes.WORD),
            ("cbReserved2", wintypes.WORD),
            ("lpReserved2", ctypes.c_void_p),
            ("hStdInput", wintypes.HANDLE),
            ("hStdOutput", wintypes.HANDLE),
            ("hStdError", wintypes.HANDLE),
        ]

    class PROCESS_INFORMATION(ctypes.Structure):
        _fields_ = [
            ("hProcess", wintypes.HANDLE),
            ("hThread", wintypes.HANDLE),
            ("dwProcessId", wintypes.DWORD),
            ("dwThreadId", wintypes.DWORD),
        ]

    class PROCESS_MEMORY_COUNTERS_EX(ctypes.Structure):
        _fields_ = [
            ("cb", wintypes.DWORD),
            ("PageFaultCount", wintypes.DWORD),
            ("PeakWorkingSetSize", ctypes.c_size_t),
            ("WorkingSetSize", ctypes.c_size_t),
            ("QuotaPeakPagedPoolUsage", ctypes.c_size_t),
            ("QuotaPagedPoolUsage", ctypes.c_size_t),
            ("QuotaPeakNonPagedPoolUsage", ctypes.c_size_t),
            ("QuotaNonPagedPoolUsage", ctypes.c_size_t),
            ("PagefileUsage", ctypes.c_size_t),
            ("PeakPagefileUsage", ctypes.c_size_t),
            ("PrivateUsage", ctypes.c_size_t),
        ]

    class FILETIME(ctypes.Structure):
        _fields_ = [("dwLowDateTime", wintypes.DWORD), ("dwHighDateTime", wintypes.DWORD)]

    class SYSTEM_POWER_STATUS(ctypes.Structure):
        _fields_ = [
            ("ACLineStatus", ctypes.c_ubyte),
            ("BatteryFlag", ctypes.c_ubyte),
            ("BatteryLifePercent", ctypes.c_ubyte),
            ("SystemStatusFlag", ctypes.c_ubyte),
            ("BatteryLifeTime", wintypes.DWORD),
            ("BatteryFullLifeTime", wintypes.DWORD),
        ]

    class MEMORYSTATUSEX(ctypes.Structure):
        _fields_ = [
            ("dwLength", wintypes.DWORD),
            ("dwMemoryLoad", wintypes.DWORD),
            ("ullTotalPhys", ctypes.c_ulonglong),
            ("ullAvailPhys", ctypes.c_ulonglong),
            ("ullTotalPageFile", ctypes.c_ulonglong),
            ("ullAvailPageFile", ctypes.c_ulonglong),
            ("ullTotalVirtual", ctypes.c_ulonglong),
            ("ullAvailVirtual", ctypes.c_ulonglong),
            ("ullAvailExtendedVirtual", ctypes.c_ulonglong),
        ]

    kernel32.CreateProcessW.argtypes = [
        wintypes.LPCWSTR,
        wintypes.LPWSTR,
        ctypes.c_void_p,
        ctypes.c_void_p,
        wintypes.BOOL,
        wintypes.DWORD,
        ctypes.c_void_p,
        wintypes.LPCWSTR,
        ctypes.POINTER(STARTUPINFOW),
        ctypes.POINTER(PROCESS_INFORMATION),
    ]
    kernel32.CreateProcessW.restype = wintypes.BOOL
    kernel32.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
    kernel32.WaitForSingleObject.restype = wintypes.DWORD
    kernel32.GetExitCodeProcess.argtypes = [wintypes.HANDLE, ctypes.POINTER(wintypes.DWORD)]
    kernel32.GetExitCodeProcess.restype = wintypes.BOOL
    kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
    kernel32.CloseHandle.restype = wintypes.BOOL
    kernel32.QueryPerformanceCounter.argtypes = [ctypes.POINTER(ctypes.c_int64)]
    kernel32.QueryPerformanceCounter.restype = wintypes.BOOL
    kernel32.QueryPerformanceFrequency.argtypes = [ctypes.POINTER(ctypes.c_int64)]
    kernel32.QueryPerformanceFrequency.restype = wintypes.BOOL
    kernel32.GetProcessTimes.argtypes = [
        wintypes.HANDLE,
        ctypes.POINTER(FILETIME),
        ctypes.POINTER(FILETIME),
        ctypes.POINTER(FILETIME),
        ctypes.POINTER(FILETIME),
    ]
    kernel32.GetProcessTimes.restype = wintypes.BOOL
    kernel32.GetProcessAffinityMask.argtypes = [
        wintypes.HANDLE,
        ctypes.POINTER(ctypes.c_size_t),
        ctypes.POINTER(ctypes.c_size_t),
    ]
    kernel32.GetProcessAffinityMask.restype = wintypes.BOOL
    kernel32.GetCurrentProcess.argtypes = []
    kernel32.GetCurrentProcess.restype = wintypes.HANDLE
    kernel32.TerminateProcess.argtypes = [wintypes.HANDLE, wintypes.UINT]
    kernel32.TerminateProcess.restype = wintypes.BOOL
    kernel32.GetSystemPowerStatus.argtypes = [ctypes.POINTER(SYSTEM_POWER_STATUS)]
    kernel32.GetSystemPowerStatus.restype = wintypes.BOOL
    kernel32.GlobalMemoryStatusEx.argtypes = [ctypes.POINTER(MEMORYSTATUSEX)]
    kernel32.GlobalMemoryStatusEx.restype = wintypes.BOOL
    psapi.GetProcessMemoryInfo.argtypes = [
        wintypes.HANDLE,
        ctypes.POINTER(PROCESS_MEMORY_COUNTERS_EX),
        wintypes.DWORD,
    ]
    psapi.GetProcessMemoryInfo.restype = wintypes.BOOL

    CREATE_NO_WINDOW = 0x08000000
    STARTF_USESHOWWINDOW = 0x00000001
    STARTF_USESTDHANDLES = 0x00000100
    WAIT_OBJECT_0 = 0x00000000
    WAIT_TIMEOUT = 0x00000102
    INFINITE = 0xFFFFFFFF


def qpc_frequency() -> int:
    if os.name != "nt":
        raise RuntimeError("the M0 harness requires Windows process APIs")
    value = ctypes.c_int64()
    if not kernel32.QueryPerformanceFrequency(ctypes.byref(value)):
        raise OSError(f"QueryPerformanceFrequency failed: {ctypes.get_last_error()}")
    return int(value.value)


def run_process(
    executable: Path,
    arguments: Sequence[str],
    cwd: Path,
    stdout_path: Path,
    stderr_path: Path,
    *,
    timeout_ms: int = 600_000,
) -> dict[str, Any]:
    """Run one child and measure QPC wall time around CreateProcessW/WaitForSingleObject."""
    if os.name != "nt":
        raise RuntimeError("run_process requires Windows")
    stdout_path.parent.mkdir(parents=True, exist_ok=True)
    stderr_path.parent.mkdir(parents=True, exist_ok=True)
    flags = getattr(os, "O_BINARY", 0)
    opened: list[int] = []
    process_handle: Any = None
    thread_handle: Any = None
    try:
        stdin_fd = os.open("NUL", os.O_RDONLY | flags)
        opened.append(stdin_fd)
        stdout_fd = os.open(stdout_path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC | flags, 0o600)
        opened.append(stdout_fd)
        stderr_fd = os.open(stderr_path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC | flags, 0o600)
        opened.append(stderr_fd)
        for descriptor in opened:
            os.set_inheritable(descriptor, True)

        startup = STARTUPINFOW()
        startup.cb = ctypes.sizeof(STARTUPINFOW)
        startup.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW
        startup.wShowWindow = 0
        startup.hStdInput = msvcrt.get_osfhandle(stdin_fd)  # type: ignore[name-defined]
        startup.hStdOutput = msvcrt.get_osfhandle(stdout_fd)  # type: ignore[name-defined]
        startup.hStdError = msvcrt.get_osfhandle(stderr_fd)  # type: ignore[name-defined]
        process_info = PROCESS_INFORMATION()
        command_line = subprocess.list2cmdline([str(executable), *arguments])
        command_buffer = ctypes.create_unicode_buffer(command_line)
        frequency = qpc_frequency()

        tick_begin = ctypes.c_int64()
        if not kernel32.QueryPerformanceCounter(ctypes.byref(tick_begin)):
            raise OSError(f"QueryPerformanceCounter(begin) failed: {ctypes.get_last_error()}")
        created = kernel32.CreateProcessW(
            str(executable),
            command_buffer,
            None,
            None,
            True,
            CREATE_NO_WINDOW,
            None,
            str(cwd),
            ctypes.byref(startup),
            ctypes.byref(process_info),
        )
        create_error = ctypes.get_last_error()
        if not created:
            raise OSError(f"CreateProcessW failed for {executable}: Win32 error {create_error}")
        process_handle = process_info.hProcess
        thread_handle = process_info.hThread
        for descriptor in opened:
            os.set_inheritable(descriptor, False)

        wait_result = kernel32.WaitForSingleObject(process_handle, timeout_ms)
        tick_end = ctypes.c_int64()
        if not kernel32.QueryPerformanceCounter(ctypes.byref(tick_end)):
            raise OSError(f"QueryPerformanceCounter(end) failed: {ctypes.get_last_error()}")
        if wait_result == WAIT_TIMEOUT:
            kernel32.TerminateProcess(process_handle, 1)
            raise TimeoutError(f"child {executable} exceeded the {timeout_ms} ms wait timeout")
        if wait_result != WAIT_OBJECT_0:
            raise OSError(f"WaitForSingleObject failed: {wait_result}")

        exit_code = wintypes.DWORD()
        if not kernel32.GetExitCodeProcess(process_handle, ctypes.byref(exit_code)):
            raise OSError(f"GetExitCodeProcess failed: {ctypes.get_last_error()}")
        creation = FILETIME()
        exit_time = FILETIME()
        kernel_time = FILETIME()
        user_time = FILETIME()
        if not kernel32.GetProcessTimes(
            process_handle,
            ctypes.byref(creation),
            ctypes.byref(exit_time),
            ctypes.byref(kernel_time),
            ctypes.byref(user_time),
        ):
            raise OSError(f"GetProcessTimes failed: {ctypes.get_last_error()}")
        memory = PROCESS_MEMORY_COUNTERS_EX()
        memory.cb = ctypes.sizeof(PROCESS_MEMORY_COUNTERS_EX)
        if not psapi.GetProcessMemoryInfo(process_handle, ctypes.byref(memory), memory.cb):
            raise OSError(f"GetProcessMemoryInfo failed: {ctypes.get_last_error()}")
        affinity_process = ctypes.c_size_t()
        affinity_system = ctypes.c_size_t()
        affinity_ok = bool(
            kernel32.GetProcessAffinityMask(process_handle, ctypes.byref(affinity_process), ctypes.byref(affinity_system))
        )

        def filetime_ms(value: FILETIME) -> float:
            ticks = (int(value.dwHighDateTime) << 32) | int(value.dwLowDateTime)
            return ticks / 10_000.0

        kernel32.CloseHandle(thread_handle)
        thread_handle = None
        kernel32.CloseHandle(process_handle)
        process_handle = None
        for descriptor in reversed(opened):
            os.close(descriptor)
        opened.clear()
        stdout_bytes = stdout_path.read_bytes()
        stderr_bytes = stderr_path.read_bytes()
        wall_ticks = int(tick_end.value) - int(tick_begin.value)
        return {
            "exit_code": int(exit_code.value),
            "wall_ticks": wall_ticks,
            "qpc_frequency_hz": frequency,
            "wall_ms": wall_ticks * 1000.0 / frequency,
            "peak_working_set_bytes": int(memory.PeakWorkingSetSize),
            "working_set_bytes": int(memory.WorkingSetSize),
            "page_fault_count": int(memory.PageFaultCount),
            "peak_pagefile_usage_bytes": int(memory.PeakPagefileUsage),
            "private_usage_bytes": int(memory.PrivateUsage),
            "user_time_ms": filetime_ms(user_time),
            "kernel_time_ms": filetime_ms(kernel_time),
            "process_creation_filetime": (int(creation.dwHighDateTime) << 32) | int(creation.dwLowDateTime),
            "process_exit_filetime": (int(exit_time.dwHighDateTime) << 32) | int(exit_time.dwLowDateTime),
            "child_process_affinity_mask": int(affinity_process.value) if affinity_ok else None,
            "child_system_affinity_mask": int(affinity_system.value) if affinity_ok else None,
            "stdout_bytes": stdout_bytes,
            "stderr_bytes": stderr_bytes,
        }
    finally:
        if thread_handle:
            kernel32.CloseHandle(thread_handle)
        if process_handle:
            kernel32.CloseHandle(process_handle)
        for descriptor in reversed(opened):
            try:
                os.close(descriptor)
            except OSError:
                pass


def process_metrics(result: dict[str, Any]) -> dict[str, Any]:
    return {
        "exit_code": result["exit_code"],
        "stdout_bytes": len(result["stdout_bytes"]),
        "stderr_bytes": len(result["stderr_bytes"]),
        "wall_ticks": result["wall_ticks"],
        "qpc_frequency_hz": result["qpc_frequency_hz"],
        "wall_ms": result["wall_ms"],
        "peak_working_set_bytes": result["peak_working_set_bytes"],
        "working_set_bytes": result["working_set_bytes"],
        "page_fault_count": result["page_fault_count"],
        "peak_pagefile_usage_bytes": result["peak_pagefile_usage_bytes"],
        "private_usage_bytes": result["private_usage_bytes"],
        "user_time_ms": result["user_time_ms"],
        "kernel_time_ms": result["kernel_time_ms"],
        "process_creation_filetime": result["process_creation_filetime"],
        "process_exit_filetime": result["process_exit_filetime"],
        "child_process_affinity_mask": result["child_process_affinity_mask"],
        "child_system_affinity_mask": result["child_system_affinity_mask"],
    }


# ---------------------------------------------------------------------------------------------
# Build metadata parsing
# ---------------------------------------------------------------------------------------------


def _command_tokens(line: str) -> list[str]:
    tokens: list[str] = []
    for match in re.finditer(r'"[^"]*"|\S+', line):
        token = match.group(0)
        tokens.append(token[1:-1] if token.startswith('"') and token.endswith('"') else token)
    return tokens


def _flags(tokens: Sequence[str]) -> list[str]:
    return [token for token in tokens[1:] if token.startswith("-") or token.startswith("/")]


def _tool_version(executable: str | None, cwd: Path) -> dict[str, Any]:
    if not executable:
        return {"available": False, "error": "no executable path parsed from the build log"}
    path = Path(executable)
    if not path.is_file():
        return {"available": False, "path": executable, "error": "compiler/linker path does not exist"}
    completed = run_capture([executable], cwd=cwd, timeout=30.0)
    text = (completed["stdout"] + "\n" + completed["stderr"]).strip()
    nonempty = [line.strip() for line in text.splitlines() if line.strip()]
    banner = nonempty[:8]
    version = None
    candidates = [
        line
        for line in nonempty
        if any(word in line for word in ("Microsoft", "Version", "Linker", "Compiler", "编译器"))
    ]
    for line in candidates + nonempty:
        match = re.search(r"\d+\.\d+\.\d+(?:\.\d+)?", line)
        if match:
            version = match.group(0)
            break
    return {
        "available": True,
        "path": executable,
        "version": version,
        "banner_lines": banner,
        "invocation_returncode": completed["returncode"],
    }


def extract_build_metadata(
    build_log_text: str | None,
    probe_build_log_text: str | None,
    cwd: Path,
    xmake_version_result: dict[str, Any] | None = None,
) -> dict[str, Any]:
    xmake = xmake_version_result or run_capture(["xmake", "--version"], cwd=cwd, timeout=20.0)
    xmake_lines = [line.strip() for line in xmake.get("stdout", "").splitlines() if line.strip()]
    metadata: dict[str, Any] = {
        "mode": "release",
        "targets": ["clubmoss", "clubmoss_core"],
        "target_probe": "m0_stage_probe (optional, not a default target)",
        "xmake_version": xmake_lines[0] if xmake_lines else None,
        "xmake_version_command": xmake,
        "requested_cpp_standard": None,
        "actual_std_flag": None,
        "compiler": {"available": False},
        "linker": {"available": False},
        "compile_command_cli_main": None,
        "compile_flags_cli_main": [],
        "compile_command_core_search": None,
        "link_command_clubmoss": None,
        "link_flags_clubmoss": [],
        "product_compile_flag_sets": [],
        "build_log_standard_probe_lines": [],
        "gaps": [],
    }
    xmake_lua = cwd / "xmake.lua"
    if xmake_lua.is_file():
        match = re.search(r'set_languages\("([^"]+)"\)', xmake_lua.read_text(encoding="utf-8", errors="replace"))
        if match:
            metadata["requested_cpp_standard"] = match.group(1)
    if not build_log_text:
        metadata["gaps"].append("no verbose default-target build log was supplied; compiler/linker flags not parsed")
        return metadata
    lines = [line.strip() for line in strip_ansi(build_log_text).splitlines() if line.strip()]
    compile_lines = [
        line
        for line in lines
        if ("cl.exe" in line.lower() and re.search(r"\s-c(?:\s|$)", line))
    ]
    link_lines = [line for line in lines if "link.exe" in line.lower()]
    metadata["build_log_standard_probe_lines"] = [
        line for line in lines if line.startswith("checking for flags (-std:c++")
    ]
    main_line = next((line for line in compile_lines if line.replace("/", "\\").endswith("src\\cli\\main.cpp")), None)
    search_line = next(
        (line for line in compile_lines if line.replace("/", "\\").endswith("src\\core\\search\\search.cpp")),
        None,
    )
    clubmoss_link_line = next(
        (
            line
            for line in link_lines
            if "-out:" in line.lower() and "\\release\\clubmoss.exe" in line.lower()
        ),
        None,
    )
    if main_line:
        tokens = _command_tokens(main_line)
        metadata["compile_command_cli_main"] = main_line
        metadata["compile_flags_cli_main"] = _flags(tokens)
        compiler_exe = tokens[0] if tokens else None
        metadata["compiler"] = _tool_version(compiler_exe, cwd)
        for token in _flags(tokens):
            if token.startswith("-std:"):
                metadata["actual_std_flag"] = token
    else:
        metadata["gaps"].append("no compile command for src/cli/main.cpp found in the verbose build log")
    if search_line:
        metadata["compile_command_core_search"] = search_line
    if clubmoss_link_line:
        tokens = _command_tokens(clubmoss_link_line)
        metadata["link_command_clubmoss"] = clubmoss_link_line
        metadata["link_flags_clubmoss"] = _flags(tokens)
        linker_exe = tokens[0] if tokens else None
        metadata["linker"] = _tool_version(linker_exe, cwd)
    else:
        metadata["gaps"].append("no link command for release clubmoss.exe found in the verbose build log")

    flag_sets: set[tuple[str, ...]] = set()
    for line in compile_lines:
        normalized = line.replace("/", "\\")
        if "\\src\\cli\\" in normalized or "\\src\\core\\" in normalized:
            tokens = _command_tokens(line)
            flags = [token for token in _flags(tokens) if not token.lower().startswith(("-fo", "/fo"))]
            flag_sets.add(tuple(flags))
    metadata["product_compile_flag_sets"] = [list(flags) for flags in sorted(flag_sets)]

    if probe_build_log_text:
        probe_lines = [line.strip() for line in strip_ansi(probe_build_log_text).splitlines() if line.strip()]
        probe_compile_lines = [
            line for line in probe_lines if "cl.exe" in line.lower() and re.search(r"\s-c(?:\s|$)", line)
        ]
        probe_link_lines = [line for line in probe_lines if "link.exe" in line.lower()]
        probe_source = next(
            (line for line in probe_compile_lines if line.replace("/", "\\").lower().endswith("benchmarks\\m0\\probe.cpp")),
            None,
        )
        probe_link = next(
            (line for line in probe_link_lines if "-out:" in line.lower() and "m0_stage_probe.exe" in line.lower()),
            None,
        )
        metadata["probe_compile_command"] = probe_source
        metadata["probe_compile_flags"] = _flags(_command_tokens(probe_source)) if probe_source else []
        metadata["probe_link_command"] = probe_link
        if probe_source is None or probe_link is None:
            metadata["gaps"].append("probe build commands were not fully found in the probe verbose log")
    else:
        metadata["probe_compile_command"] = None
        metadata["probe_compile_flags"] = []
        metadata["probe_link_command"] = None
        metadata["gaps"].append("no probe verbose build log was supplied")
    return metadata


# ---------------------------------------------------------------------------------------------
# Evidence collection
# ---------------------------------------------------------------------------------------------


def copy_evidence_file(source: Path, destination_dir: Path, filename: str) -> dict[str, Any]:
    destination = destination_dir / filename
    shutil.copyfile(source, destination)
    data = destination.read_bytes()
    return {
        "source": str(source),
        "saved_as": destination.name,
        "bytes": len(data),
        "sha256": sha256_bytes(data),
    }


def copy_verification_dir(source: Path, destination: Path) -> dict[str, Any]:
    destination.mkdir(parents=True, exist_ok=True)
    files: list[dict[str, Any]] = []
    for path in sorted(source.rglob("*")):
        if not path.is_file():
            continue
        relative = path.relative_to(source)
        target = destination / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(path, target)
        data = target.read_bytes()
        files.append({"relative_path": relative.as_posix(), "bytes": len(data), "sha256": sha256_bytes(data)})
    summary_path = source / "summary.txt"
    summary_text = summary_path.read_text(encoding="utf-8", errors="replace") if summary_path.is_file() else None
    return {"source": str(source), "saved_as": "verification", "files": files, "summary_text": summary_text}


def copy_side_executable(source: Path, destination: Path) -> dict[str, Any]:
    destination.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(source, destination)
    data = destination.read_bytes()
    return {"path": str(destination), "bytes": len(data), "sha256": sha256_bytes(data)}


def parse_report_file(path: Path) -> tuple[dict[str, Any], int, str]:
    data = path.read_bytes()
    report = tomllib.loads(data.decode("utf-8"))
    return report, len(data), sha256_bytes(data)


def cli_arguments(config_arg: str, features_arg: str, report_arg: str) -> list[str]:
    return [
        "--config",
        config_arg,
        "--features",
        features_arg,
        "--report",
        report_arg,
        "--seed",
        str(SEED),
        "--budget",
        str(BUDGET),
        "--top-k",
        str(TOP_K),
    ]


def invoke_process(
    executable: Path,
    arguments: Sequence[str],
    cwd: Path,
    workdir: Path,
    tag: str,
) -> tuple[dict[str, Any], str, str]:
    stdout_path = workdir / "logs" / f"{tag}.stdout.log"
    stderr_path = workdir / "logs" / f"{tag}.stderr.log"
    result = run_process(executable, arguments, cwd, stdout_path, stderr_path)
    stdout_text = decode_text(result["stdout_bytes"])
    stderr_text = decode_text(result["stderr_bytes"])
    return result, stdout_text, stderr_text


def build_summary(
    run_id: str,
    environment: dict[str, Any],
    samples: list[dict[str, Any]],
    probes: list[dict[str, Any]],
    warmups: list[dict[str, Any]],
    reference_report: dict[str, Any],
    reference_digest: str,
) -> tuple[dict[str, Any], str]:
    semantic = semantic_payload(reference_report)
    calibration = semantic["calibration"]
    summary_data: dict[str, Any] = {
        "run_id": run_id,
        "generated_at_utc": utc_now(),
        "protocol": protocol_description(),
        "measured_code_commit": environment.get("git", {}).get("head"),
        "semantic": {
            "reference_digest": reference_digest,
            "digest_algorithm": protocol_description()["semantic_digest"],
            "excluded_fields": ["inputs.config_path", "inputs.features_path", "[timings]"],
            "timed_release_reports": len(samples),
            "probe_reports": len(probes),
            "warmup_reports": len(warmups),
            "all_semantically_equal": True,
            "format_version": semantic["format_version"],
            "search": semantic["search"],
            "summary": semantic["summary"],
            "evaluations": semantic["evaluations"],
            "calibration": dict_without_keys(calibration, ["slots"]),
            "calibration_slots": calibration.get("slots", []),
            "baseline": semantic["baseline"],
            "candidates": semantic["candidates"],
        },
        "scenarios": {},
        "probe": {"n": len(probes)},
    }

    def pair_rows(scenario_samples: list[dict[str, Any]]) -> list[dict[str, Any]]:
        grouped: dict[str, dict[str, dict[str, Any]]] = {}
        for sample in scenario_samples:
            grouped.setdefault(sample["pair_id"], {})[sample["side"]] = sample
        rows: list[dict[str, Any]] = []
        for pair_id, sides in grouped.items():
            if set(sides) != {"A", "B"}:
                raise ValueError(f"pair {pair_id} is missing a side")
            a = sides["A"]
            b = sides["B"]
            if a["order"] != b["order"]:
                raise ValueError(f"pair {pair_id} has inconsistent order metadata")
            rows.append(
                {
                    "pair_id": pair_id,
                    "round": a["round"],
                    "pair_in_round": a["pair_in_round"],
                    "logical_pair": a["logical_pair"],
                    "order": a["order"],
                    "a_ms": a["wall_ms"],
                    "b_ms": b["wall_ms"],
                    "change_percent": (a["wall_ms"] - b["wall_ms"]) / a["wall_ms"] * 100.0,
                }
            )
        rows.sort(key=lambda row: (row["round"], row["pair_in_round"]))
        return rows

    for scenario in ("cold", "warm"):
        scenario_samples = [sample for sample in samples if sample["scenario"] == scenario]
        if len(scenario_samples) != 2 * SAMPLES_PER_SIDE_PER_SCENARIO:
            raise ValueError(f"{scenario}: expected {2 * SAMPLES_PER_SIDE_PER_SCENARIO} samples")
        scenario_summary: dict[str, Any] = {"sides": {}, "pairs": []}
        pairs = pair_rows(scenario_samples)
        scenario_summary["pairs"] = pairs
        for side in ("A", "B"):
            side_samples = [sample for sample in scenario_samples if sample["side"] == side]
            if len(side_samples) != SAMPLES_PER_SIDE_PER_SCENARIO:
                raise ValueError(f"{scenario}/{side}: expected {SAMPLES_PER_SIDE_PER_SCENARIO} samples")
            scenario_summary["sides"][side] = {
                "n": len(side_samples),
                "wall_ms": summarize([sample["wall_ms"] for sample in side_samples], "ms"),
                "peak_working_set_bytes": summarize(
                    [sample["peak_working_set_bytes"] for sample in side_samples], "bytes"
                ),
                "user_time_ms": summarize([sample["user_time_ms"] for sample in side_samples], "ms"),
                "kernel_time_ms": summarize([sample["kernel_time_ms"] for sample in side_samples], "ms"),
                "page_fault_count": summarize([sample["page_fault_count"] for sample in side_samples], "count"),
            }
        paired = paired_change_stats([(row["a_ms"], row["b_ms"]) for row in pairs])
        paired["order_groups"] = {}
        for order in ("A-first", "B-first"):
            group_rows = [row for row in pairs if row["order"] == order]
            group_stats = paired_change_stats([(row["a_ms"], row["b_ms"]) for row in group_rows])
            paired["order_groups"][order] = {
                "n": group_stats["n"],
                "median_percent": group_stats["median_percent"],
                "q1_percent": group_stats["q1_percent"],
                "q3_percent": group_stats["q3_percent"],
                "min_percent": group_stats["min_percent"],
                "max_percent": group_stats["max_percent"],
                "a_faster": group_stats["a_faster"],
                "b_faster": group_stats["b_faster"],
                "ties": group_stats["ties"],
            }
        scenario_summary["paired_change"] = paired

        def timing_aggregate(field: str) -> dict[str, Any]:
            values = [float(sample["timings"][field]) for sample in scenario_samples]
            shares = [value / sample["wall_ms"] * 100.0 for value, sample in zip(values, scenario_samples)]
            return {
                "stats": summarize(values, "ms"),
                "median_share_of_external_wall_percent": statistics.median(shares),
            }

        fields_summary = {field: timing_aggregate(field) for field in CLI_REPORT_TIMING_FIELDS}
        external_wall = summarize([sample["wall_ms"] for sample in scenario_samples], "ms")
        derived: dict[str, Any] = {}
        for name, values in (
            (
                "cli_shell_ms",
                [
                    float(sample["timings"]["cli_elapsed_ms"]) - float(sample["timings"]["total_ms"])
                    for sample in scenario_samples
                ],
            ),
            (
                "outside_cli_elapsed_ms",
                [sample["wall_ms"] - float(sample["timings"]["cli_elapsed_ms"]) for sample in scenario_samples],
            ),
        ):
            shares = [value / sample["wall_ms"] * 100.0 for value, sample in zip(values, scenario_samples)]
            derived[name] = {
                "stats": summarize(values, "ms"),
                "median_share_of_external_wall_percent": statistics.median(shares),
            }
        scenario_summary["release_timings_pooled"] = {
            "n": len(scenario_samples),
            "external_wall_ms": external_wall,
            "fields": fields_summary,
            "derived": derived,
        }
        summary_data["scenarios"][scenario] = scenario_summary

    probe_summary: dict[str, Any] = {"n": len(probes), "stages": {}}
    for field in PROBE_STAGE_ORDER:
        values = [float(sample["stages"][field]) for sample in probes]
        totals = [float(sample["probe"]["probe_total_ms"]) for sample in probes]
        shares = [value / total * 100.0 for value, total in zip(values, totals)]
        probe_summary["stages"][field] = {
            "stats": summarize(values, "ms"),
            "median_share_of_probe_internal_total_percent": statistics.median(shares),
        }
    probe_summary["external_wall_ms"] = summarize([sample["wall_ms"] for sample in probes], "ms")
    probe_summary["peak_working_set_bytes"] = summarize(
        [sample["peak_working_set_bytes"] for sample in probes], "bytes"
    )
    summary_data["probe"] = probe_summary

    # ---- Markdown report -------------------------------------------------------------------
    env = environment
    git = env["git"]
    build = env["build"]
    inputs = env["inputs"]
    lines: list[str] = []
    lines += [
        f"# Clubmoss M0 release performance baseline — `{run_id}`",
        "",
        "**Decision: baseline-only; no optimization landed.** This ticket establishes an "
        "uninstrumented release-binary baseline and evidence bundle only. Default computational "
        "semantics, defaults, options, report schema, and the evaluation budget are unchanged. "
        "C1, S1, S2 and the other conditional candidates are **not implemented** here.",
        "",
        "## Scope and protocol",
        "",
        f"- **Measured source**: branch `{git.get('branch')}`, commit `{git.get('head')}`"
        + (f" — {git.get('subject')}" if git.get("subject") else "")
        + ". Tracked worktree state at capture: "
        + ("clean (empty `git status --porcelain --untracked-files=no`)." if not git.get("status_tracked") else "see `environment.json`.")
        + " This results directory was created after that capture and is added by the immediately "
        "following evidence-only commit; the measured code commit and evidence commit are distinct.",
        f"- **Primary executable**: the release target `clubmoss`, built from the measured commit; "
        f"`{env['executables']['source']['bytes']}` bytes, SHA-256 "
        f"`{env['executables']['source']['sha256']}`. Copies A and B are separate files with the "
        f"same SHA-256 (`{env['executables']['copy_a']['sha256']}`), giving an A/A same-version control. "
        "The report digest is not affected by copy selection.",
        "- **Workload**: fixed real-derived bilingual fixture `examples/real-bilingual/features.toml` "
        "(70,359 bytes, 30 chars / 256 pairs / 256 bigrams / 256 trigrams per language; derived integer "
        "counts, **data rights unresolved** — see caveat below) and benchmark-only config "
        "`benchmarks/m0/config.toml` (derived from `examples/real-bilingual/config.toml`; only "
        "`[engine] max_epochs` 5→1000 and `epoch_stagnation_limit` 2→1000 differ). CLI arguments: "
        "`--seed 0 --budget 4800 --top-k 5`; flaw penalty and time limit are omitted, so the report "
        "records default `flaw_penalty = 0.01` and `time_limit_ms = 0` (unlimited).",
        "- **Process protocol**: every timed sample is a fresh `clubmoss.exe` child process. "
        "COLD = the first benchmark block, with no warmup and no prior same-case invocation; "
        "WARM = fresh processes for the same binary and inputs after untimed warmup. **OS file and "
        "loader caches were not flushed** (unprivileged harness); no claim is made that the first "
        "cold samples are truly cache-cold, and the correctness tests run before collection may "
        "already have warmed the loader and fixture pages.",
        f"- **Samples**: {PAIR_ROUNDS} rounds × {PAIRS_PER_ROUND} adjacent A/B pairs per round × 2 "
        f"sides = {SAMPLES_PER_SIDE_PER_SCENARIO} timed processes per side per scenario; "
        f"{4 * SAMPLES_PER_SIDE_PER_SCENARIO} timed release processes in total. Pair order rotates "
        "by `(round + pair_in_round)`: A-first when even, B-first otherwise, so every logical pair "
        "sees both orderings across rounds. Every A and B pair member is adjacent in execution order.",
        f"- **Warmup (not samples)**: {WARMUP_ROUNDS} CLI warmup rounds × 2 sides = "
        f"{WARMUP_ROUNDS * 2} untimed CLI runs (A→B then B→A), then {PROBE_WARMUP_RUNS} untimed "
        "probe run before the timed probe rounds. All warmup runs are recorded separately in "
        "`warmups.jsonl` and excluded from every statistic.",
        "- **Primary metric**: parent-measured process wall time using Windows "
        "`QueryPerformanceCounter` immediately before `CreateProcessW` through immediately after "
        "`WaitForSingleObject` returns; this includes process startup, the complete CLI work, "
        "report publication and exit-signaling, and excludes parent report parsing/harness work. "
        "Sampled QPC ticks and frequency are kept in every raw sample.",
        "- **Peak memory**: Win32 `GetProcessMemoryInfo(...).PeakWorkingSetSize` on the still-valid "
        "child process handle after exit. Raw samples also keep working set at query, page-fault "
        "count, peak pagefile usage, private usage, user/kernel CPU time and process affinity mask.",
        "- **Dispersion**: median, Q1, Q3, IQR, min–max and unscaled MAD (median absolute deviation). "
        "Quantiles use R-7 linear interpolation at `h = (n−1)p`. Paired change is `(A−B)/A × 100%` "
        "for each adjacent A/B pair; positive means B was faster (A took longer).",
        "- **Correctness**: every raw report is kept under `reports/`; semantic equality and "
        "invariants are checked on every sample (see below).",
        "",
        "## Primary result: process wall time and peak working set",
        "",
    ]
    primary_rows: list[list[Any]] = []
    for scenario in ("cold", "warm"):
        for side in ("A", "B"):
            data = summary_data["scenarios"][scenario]["sides"][side]
            wall = data["wall_ms"]
            peak = data["peak_working_set_bytes"]
            primary_rows.append(
                [
                    scenario,
                    side,
                    data["n"],
                    f"{wall['median_ms']:.3f}",
                    f"{wall['iqr_ms']:.3f} ({wall['q1_ms']:.3f}–{wall['q3_ms']:.3f})",
                    f"{wall['min_ms']:.3f}–{wall['max_ms']:.3f}",
                    f"{wall['mad_ms']:.3f}",
                    f"{peak['median_bytes'] / 1048576:.3f}",
                    f"{peak['iqr_bytes'] / 1048576:.3f} ({peak['q1_bytes'] / 1048576:.3f}–{peak['q3_bytes'] / 1048576:.3f})",
                    f"{peak['min_bytes'] / 1048576:.3f}–{peak['max_bytes'] / 1048576:.3f}",
                ]
            )
    lines += md_table(
        [
            "Scenario",
            "Side",
            "n",
            "Wall median (ms)",
            "Wall IQR (Q1–Q3) ms",
            "Wall min–max ms",
            "Wall MAD ms",
            "Peak WS median (MiB)",
            "Peak WS IQR (Q1–Q3) MiB",
            "Peak WS min–max MiB",
        ],
        primary_rows,
    )
    lines += [
        "",
        "Raw peak working set is recorded in bytes; the table converts with 1 MiB = 1,048,576 bytes. "
        "Full mean/MAD/CPU/page-fault summaries are in `summary.json` and every sample is in `samples.jsonl`.",
        "",
        "### A/A paired change and natural variation",
        "",
    ]
    pair_rows_md: list[list[Any]] = []
    order_lines: list[str] = []
    for scenario in ("cold", "warm"):
        paired = summary_data["scenarios"][scenario]["paired_change"]
        pair_rows_md.append(
            [
                scenario,
                paired["n"],
                f"{paired['median_percent']:.3f}",
                f"{paired['iqr_percent']:.3f} ({paired['q1_percent']:.3f}–{paired['q3_percent']:.3f})",
                f"{paired['min_percent']:.3f}–{paired['max_percent']:.3f}",
                f"{paired['mad_percent']:.3f}",
                f"{paired['a_faster']}/{paired['b_faster']}/{paired['ties']}",
                paired["abs_ge_3_percent_count"],
            ]
        )
        groups = paired["order_groups"]
        order_lines.append(
            f"- {scenario}: A-first pairs n={groups['A-first']['n']}, median Δ "
            f"{groups['A-first']['median_percent']:.3f}%; B-first pairs n={groups['B-first']['n']}, "
            f"median Δ {groups['B-first']['median_percent']:.3f}%."
        )
    lines += md_table(
        [
            "Scenario",
            "Pairs",
            "Median Δ%",
            "IQR Δ% (Q1–Q3)",
            "Min–max Δ%",
            "MAD Δ%",
            "A faster / B faster / ties",
            "Pairs with |Δ%| ≥ 3%",
        ],
        pair_rows_md,
    )
    lines += [
        "",
        "Δ = `(A−B)/A × 100%`; A faster means A's absolute wall time was lower. "
        "Order split:",
        "",
        *order_lines,
        "",
        "Because A and B are byte-identical copies of the same release executable (same SHA-256), "
        "the faster-side counts, paired-change spread and any sign preference are **natural "
        "process/machine variation**, not evidence that one copy is faster. The |Δ| ≥ 3% column is "
        "context for the later retention rule; it is not a pass/fail threshold and no A/A pair is "
        "used to promote an optimization.",
        "",
        "## Stage attribution (nested layers; do not add across sources)",
        "",
        "The layers below are explicitly nested, not a flat sum:",
        "",
        "1. **External wall time (parent, primary)** — `QueryPerformanceCounter` around "
        "`CreateProcessW`/`WaitForSingleObject`. It contains everything below plus loader/startup, "
        "scheduling, the publication tail excluded from `cli_elapsed_ms`, and exit signaling.",
        "2. **`cli_elapsed_ms` (release report)** — starts at the top of `wmain` (before wide-argv "
        "conversion and argument parsing) and ends when the complete report body has been written to "
        "the temp file and flushed once. It **excludes** patching the self-referential elapsed field, "
        "the final flush, close, atomic replace/write-through, and process teardown. It includes "
        "argument parsing, input read/hash, TOML parse/decode, the whole core `run`, report build, "
        "and temp-file write + first flush.",
        "3. **`total_ms` = five disjoint core stages (release report `[timings]`)** — "
        "`validation_problem_ms` (problem construction + search-param validation), `calibration_ms`, "
        "`baseline_ms` (QWERTY baseline evaluation), `search_ms` (search core only), and "
        "`ranking_finalization_ms` (baseline ranking, candidate filtering/deduplication, result "
        "assembly). `total_ms` spans the same start/end points, so these five sum to `total_ms` "
        "within floating-point hair; they are nested inside `cli_elapsed_ms`, not additional to it.",
        "4. **Release-derived shell layers** — `cli_elapsed_ms − total_ms` is the non-core shell "
        "inside the self-timer (argv/args, read/hash/parse/decode, report build, temp write + first "
        "flush, plus unmeasured overhead); `external_wall_ms − cli_elapsed_ms` is outside the "
        "self-timer (process creation/loader before `wmain`, the excluded publication tail, and "
        "teardown). These are arithmetic derivations from the same release sample.",
        "5. **Benchmark-only probe (supporting attribution only)** — a separate non-default "
        "executable built from the same unmodified core library and CLI adapter sources. It is not "
        "the release CLI and its absolute timings are never used as the primary baseline. It times "
        "already-existing calls: `parse_args`, the CLI-style read+`sha256`, `parse_toml`, "
        "`decode_config`/`decode_features`, `run`, `build_report`, and `write_report_atomically`. "
        "`report_build_ms` covers in-memory report model construction + TOML formatting/encoding "
        "only; `report_write_ms` covers the entire atomic writer (temp create, full body write, "
        "first flush, elapsed sampling/patch, final flush, close, atomic replace/write-through) — "
        "it fuses the part inside `cli_elapsed_ms` with the excluded tail and cannot be split at "
        "the existing public boundary. Probe timings come from separate runs of a different "
        "executable and must not be added to release-sample numbers.",
        "",
    ]
    for scenario in ("cold", "warm"):
        rt = summary_data["scenarios"][scenario]["release_timings_pooled"]
        lines += [f"### Release report `[timings]` — {scenario} (A+B pooled, n={rt['n']})", ""]
        rows: list[list[Any]] = []
        rows.append(
            [
                "external_wall_ms (parent, primary)",
                "parent QPC",
                f"{rt['external_wall_ms']['median_ms']:.3f}",
                f"{rt['external_wall_ms']['iqr_ms']:.3f} ({rt['external_wall_ms']['q1_ms']:.3f}–{rt['external_wall_ms']['q3_ms']:.3f})",
                f"{rt['external_wall_ms']['min_ms']:.3f}–{rt['external_wall_ms']['max_ms']:.3f}",
                "100.000",
            ]
        )
        for field in CLI_REPORT_TIMING_FIELDS:
            value = rt["fields"][field]
            stats = value["stats"]
            rows.append(
                [
                    field,
                    "release report",
                    f"{stats['median_ms']:.3f}",
                    f"{stats['iqr_ms']:.3f} ({stats['q1_ms']:.3f}–{stats['q3_ms']:.3f})",
                    f"{stats['min_ms']:.3f}–{stats['max_ms']:.3f}",
                    f"{value['median_share_of_external_wall_percent']:.2f}",
                ]
            )
        for name, label in (
            ("cli_shell_ms", "cli_elapsed_ms − total_ms"),
            ("outside_cli_elapsed_ms", "external_wall_ms − cli_elapsed_ms"),
        ):
            value = rt["derived"][name]
            stats = value["stats"]
            rows.append(
                [
                    name,
                    f"derived; {label}",
                    f"{stats['median_ms']:.3f}",
                    f"{stats['iqr_ms']:.3f} ({stats['q1_ms']:.3f}–{stats['q3_ms']:.3f})",
                    f"{stats['min_ms']:.3f}–{stats['max_ms']:.3f}",
                    f"{value['median_share_of_external_wall_percent']:.2f}",
                ]
            )
        lines += md_table(
            ["Field", "Source / zone", "Median ms", "IQR ms (Q1–Q3)", "Min–max ms", "Median share of external wall %"],
            rows,
        )
        lines += [
            "",
            "Shares are the median of per-sample ratios, not the ratio of medians. Rows are nested "
            "layers or alternative views; shares are not additive across the whole table. The "
            "five core stage rows are mutually disjoint and lie inside `total_ms` / `cli_elapsed_ms` / "
            "external wall.",
            "",
        ]

    probe_summary_data = summary_data["probe"]
    n_probe = probe_summary_data["n"]
    lines += [
        f"### Supporting probe stage attribution (n={n_probe} timed rounds; separate non-default probe executable)",
        "",
    ]
    probe_rows: list[list[Any]] = []
    probe_labels = {
        "args_parse_ms": "parse_args only (probe `main(char**)`; no wide-argv conversion)",
        "input_read_ms": "config + features read (ifstream/rdbuf, same pattern as CLI local reader)",
        "input_hash_ms": "SHA-256 of raw config + features text",
        "toml_parse_ms": "parse_toml(config) + parse_toml(features)",
        "decode_ms": "decode_config + decode_features",
        "core_run_ms": "one clubmoss::run call (nested stage split: see release table; raw probe keeps RunStats)",
        "report_build_ms": "build_report: in-memory report model + TOML formatting/encoding",
        "report_write_ms": "whole write_report_atomically: temp create/write/first flush + elapsed patch + final flush/close/atomic replace",
        "probe_internal_total_ms": "top of probe main → write_report_atomically returns (before stdout JSON printing)",
        "residual_ms": "probe_internal_total_ms − sum of the eight disjoint rows above",
    }
    for field in PROBE_STAGE_ORDER:
        value = probe_summary_data["stages"][field]
        stats = value["stats"]
        probe_rows.append(
            [
                field,
                probe_labels[field],
                f"{stats['median_ms']:.3f}",
                f"{stats['iqr_ms']:.3f} ({stats['q1_ms']:.3f}–{stats['q3_ms']:.3f})",
                f"{stats['min_ms']:.3f}–{stats['max_ms']:.3f}",
                f"{value['median_share_of_probe_internal_total_percent']:.2f}",
            ]
        )
    lines += md_table(
        ["Probe field", "Boundary measured", "Median ms", "IQR ms (Q1–Q3)", "Min–max ms", "Median share of probe internal total %"],
        probe_rows,
    )
    lines += [
        "",
        "The probe's own external wall median is "
        f"{probe_summary_data['external_wall_ms']['median_ms']:.3f} ms and its peak working-set median is "
        f"{probe_summary_data['peak_working_set_bytes']['median_bytes'] / 1048576:.3f} MiB; both are "
        "supporting context only. `probe.jsonl` also retains per-file read/hash/parse/decode fields "
        "and the probe's nested RunStats values. Because the probe is a different executable and "
        "harness, its absolute values should be used to locate adapter cost, not as a substitute "
        "for release report fields or the parent-measured release wall time.",
        "",
        "## Correctness consistency and semantic digest",
        "",
    ]
    sem = summary_data["semantic"]
    lines += [
        f"- All **{sem['timed_release_reports']}** timed release reports, **{sem['probe_reports']}** "
        f"timed probe reports and **{sem['warmup_reports']}** warmup reports were parsed and are "
        "semantically identical to the reference report. The digest is the same for every sample.",
        f"- **Semantic digest (SHA-256)**: `{sem['reference_digest']}`",
        "- Digest construction: parse TOML, remove only `inputs.config_path`, `inputs.features_path`, "
        "and the whole `[timings]` table, serialize the remaining structure as sorted-key compact "
        "JSON (UTF-8), then SHA-256. Input SHA-256 values, format version, search parameters, all "
        "calibration slots and bounds, summary/stop reason, evaluation counts, baseline, every "
        "candidate layout and per-language cost/normalized/contribution/veto values, ranks and "
        "order are inside the digest. Raw sample reports are archived under `reports/` and "
        "`probe-reports/`; the harness also compares the parsed semantic structures for equality "
        "(not only the digest).",
        f"- **Full budget reached**: stop reason `{sem['summary']['stop_reason']}`, search "
        f"evaluations `{sem['evaluations']['search']}`, calibration evaluations "
        f"`{sem['evaluations']['calibration']}`, epochs `{sem['summary']['epochs']}`, restarts "
        f"`{sem['summary']['restarts']}`, requested K `{sem['summary']['requested_k']}`, feasible "
        f"count `{sem['summary']['feasible_count']}`.",
        f"- **Result invariants**: calibration domain `{sem['calibration'].get('domain_id')}`, "
        f"algorithm_version `{sem['calibration'].get('algorithm_version')}`, numeric_policy_version "
        f"`{sem['calibration'].get('numeric_policy_version')}`, calibration seed "
        f"`{sem['calibration'].get('seed')}`, calibration evaluation budget "
        f"`{sem['calibration'].get('evaluation_budget')}`; archive inserted/duplicate/evicted "
        f"`{sem['summary'].get('archive_inserted_count')}/{sem['summary'].get('archive_duplicate_count')}/"
        f"{sem['summary'].get('archive_evicted_count')}`, truncated `{sem['summary'].get('archive_truncated')}`, "
        f"best loss `{sem['summary'].get('best_loss')}`; QWERTY baseline feasible "
        f"`{sem['baseline'].get('feasible')}`, rank `{sem['baseline'].get('rank')}`, total score "
        f"`{sem['baseline'].get('total_score')}`.",
        "- **Candidate summary (order and ranks are semantic)**:",
        "",
    ]
    candidate_rows: list[list[Any]] = []
    for candidate in sem["candidates"]:
        candidate_rows.append(
            [
                candidate.get("rank"),
                candidate.get("feasible"),
                candidate.get("total_score"),
                candidate.get("violation_count"),
            ]
        )
    lines += md_table(["Candidate rank", "Feasible", "Total score", "Violation count"], candidate_rows)
    lines += [
        "",
        "The baseline and all candidates' complete layouts, six raw/normalized/contribution values "
        "per candidate, veto entries and ranks are in the raw reports; they are all covered by the "
        "semantic digest above.",
        "",
    ]
    verification = env.get("verification")
    if verification and verification.get("summary_text"):
        lines += [
            "### Correctness verification record (run before collection)",
            "",
            "```text",
            verification["summary_text"].rstrip(),
            "```",
            "",
        ]
    if verification and verification.get("files"):
        lines += [
            "Full verification logs are retained under `verification/` ("
            + ", ".join(f"`{item['relative_path']}`" for item in verification["files"])
            + ").",
            "",
        ]
    lines += [
        "## Environment, build, and inputs",
        "",
    ]
    os_info = env["os"]
    cpu_info = env["cpu"]
    power = env["power"]
    affinity = env["affinity"]
    memory = env["memory"]
    comp = build.get("compiler", {})
    linker = build.get("linker", {})
    registry_os = os_info.get("registry", {}).get("values", {})
    cim_os = os_info.get("cim", {}) if isinstance(os_info.get("cim"), dict) else {}
    os_label = cim_os.get("Caption") or registry_os.get("ProductName") or os_info.get("platform")
    build_number = cim_os.get("BuildNumber") or registry_os.get("CurrentBuild") or (os_info.get("windows_version") or {}).get("build")
    ubr = registry_os.get("UBR")
    lines += md_table(
        ["Fact", "Recorded value"],
        [
            ["Measured source commit", f"`{git.get('head')}` (branch `{git.get('branch')}`)"],
            [
                "Tracked worktree state at capture",
                "clean (`git status --porcelain=v1 --untracked-files=no` empty)"
                if not git.get("status_tracked")
                else "dirty; see `environment.json`",
            ],
            ["Build mode / product target", f"{build.get('mode')} / `clubmoss` (core static lib `clubmoss_core`)"],
            ["xmake version", build.get("xmake_version") or "unavailable"],
            ["Compiler", f"{comp.get('version') or 'unavailable'}; `{comp.get('path') or 'unknown'}`"],
            ["Linker", f"{linker.get('version') or 'unavailable'}; `{linker.get('path') or 'unknown'}`"],
            [
                "C++ standard",
                f"requested `{build.get('requested_cpp_standard')}` (xmake `set_languages`); actual compile flag `{build.get('actual_std_flag')}`",
            ],
            ["Release compile flags (src/cli/main.cpp)", " ".join(build.get("compile_flags_cli_main", [])) or "unavailable"],
            ["Release link flags (clubmoss.exe)", " ".join(build.get("link_flags_clubmoss", [])) or "unavailable"],
            ["Binary", f"`{env['executables']['source']['bytes']}` bytes; SHA-256 `{env['executables']['source']['sha256']}`"],
            ["Probe binary", f"`{env['executables']['probe']['bytes']}` bytes; SHA-256 `{env['executables']['probe']['sha256']}`"],
            ["OS", f"{os_label}; version {os_info.get('version')}; build {build_number}" + (f".{ubr}" if ubr not in (None, "") else "") + "; " + str(os_info.get("platform"))],
            [
                "CPU",
                f"{cpu_info.get('name')}; physical cores {cpu_info.get('physical_cores')}, logical cores "
                f"{cpu_info.get('logical_cores')} (os.cpu_count()={cpu_info.get('os_cpu_count')}); max clock "
                f"{cpu_info.get('max_clock_mhz')} MHz",
            ],
            [
                "Physical memory",
                f"{memory.get('total_physical_bytes', 0) / (1024 ** 3):.2f} GiB total; "
                f"{memory.get('available_physical_bytes', 0) / (1024 ** 3):.2f} GiB available at capture",
            ],
            [
                "Power",
                f"scheme `{power.get('scheme', {}).get('guid')}` ({(power.get('scheme', {}).get('raw') or '').replace(chr(10), ' ')}); AC online "
                f"{power.get('ac_online')} (ACLineStatus={power.get('ac_line_status')}, BatteryFlag={power.get('battery_flag')})",
            ],
            [
                "Affinity",
                f"harness process `{affinity.get('process_mask_hex')}`, system `{affinity.get('system_mask_hex')}`; "
                + "children " + str(sorted({str(sample.get("child_process_affinity_mask")) for sample in samples})),
            ],
            [
                "Parallel env",
                ", ".join(f"`{key}={value if value is not None else '<unset>'}`" for key, value in env["parallel_environment"].items()),
            ],
            [
                "Core threading",
                "single-threaded by design; no parallel CLI option; harness uses one child at a time",
            ],
        ],
    )
    lines += [
        "",
        "Representative verbatim release commands from the verbose build log:",
        "",
        "```text",
        build.get("compile_command_cli_main") or "unavailable",
        build.get("link_command_clubmoss") or "unavailable",
        "```",
        "",
        "All product compile flag sets and the raw verbose configure/build/probe logs are retained "
        "under `build/`; the full metadata is in `environment.json`.",
        "",
        "### Fixed inputs and effective parameters",
        "",
    ]
    inputs_rows: list[list[Any]] = []
    for role in ("config", "features"):
        item = inputs[role]
        inputs_rows.append([role, f"`{item['path_as_passed']}`", item["bytes"], f"`{item['sha256']}`"])
    lines += md_table(["Role", "Path (as passed to CLI)", "Bytes", "SHA-256"], inputs_rows)
    lines += [
        "",
        f"- Effective core config: `{json.dumps(env['inputs']['effective_config'].get('engine', {}), sort_keys=True)}`; "
        "full config snapshot is in `environment.json`. Benchmark config differs from the example config "
        "only in `max_epochs` (5→1000) and `epoch_stagnation_limit` (2→1000); no example default was changed.",
        f"- Effective search params (also in every report): `{json.dumps(sem['search'], sort_keys=True)}`.",
        "- Effective gram counts (raw entry counts, occurrences from the fixture tables; each table's "
        "`sum_of_counts` equals its `retained_occurrences`):",
        "",
    ]
    grams_rows: list[list[Any]] = []
    for language in ("chinese", "english"):
        for table in ("char_counts", "pair_counts", "bigram_counts", "trigram_counts"):
            item = inputs["effective_gram_counts"][language][table]
            grams_rows.append(
                [
                    language,
                    table,
                    item["entries"],
                    item["total_occurrences"],
                    item["retained_occurrences"],
                    item["sum_of_counts"],
                ]
            )
    lines += md_table(
        ["Language", "Table", "Entries", "total_occurrences", "retained_occurrences", "sum of entry counts"],
        grams_rows,
    )
    lines += [
        "",
        "### Fixture provenance, rights caveat, and cache state",
        "",
        "- The fixture is the ticket-07 **real-derived** bilingual fixture in `examples/real-bilingual/`: "
        "its integer counts were mechanically mapped from two legacy corpus cache payloads (Chinese and "
        "English). Raw legacy books and cache payloads are not committed here or in the fixture. "
        "Provenance source hashes, the conversion rule, `top_n = 256` cutoff and count totals are "
        "documented in `examples/real-bilingual/README.md`.",
        "- **Data rights are unresolved**: the derived counts are included for local research, "
        "validation and test use only, are not a production corpus and are **not cleared for "
        "redistribution**. This bundle does not resolve or claim a license for the underlying source "
        "data. This is a derived-count fixture, not a statement that the real-sample licensing "
        "decision is settled.",
        "- **Cache state**: OS file/loader caches were **not flushed** and no privileged cache-drop was "
        "attempted. The cold block has no warmup and no prior same-case run, but build staging, the "
        "correctness tests (which invoke the release CLI on other configurations), and the staging "
        "copies themselves can warm OS caches; only the earliest cold samples could plausibly be "
        "cache-cold. Warm uses untimed warmups on the same inputs; OS caches are still not flushed. "
        "The core has no persistent search cache across processes.",
        "- **Warmup handling**: CLI warmups and the probe warmup are in `warmups.jsonl` and are not "
        "counted in any primary or paired statistic. All warmups exited 0 and matched the same "
        "semantic digest.",
        "",
        "## Reproduction",
        "",
        "From the worktree root in PowerShell (local TEMP/TMP avoids host temp-ACL issues):",
        "",
        "```powershell",
        "$env:TEMP = Join-Path $PWD 'build\\tmp'; $env:TMP = $env:TEMP",
        "xmake f -c -m release -y",
        "xmake build -v -y",
        "xmake build -v -y m0_stage_probe",
        "xmake run unit_tests_core",
        "xmake run e2e_tests_cli",
        "# then the harness, with the exact argv recorded in environment.json:",
        "& '" + environment["harness"]["python_executable"] + "' "
        + subprocess.list2cmdline(environment.get("command_line", {}).get("argv", [])),
        "```",
        "",
        "`m0_stage_probe` is `set_default(false)` and is not built by the ordinary default-target "
        "build; it exists only for supporting stage attribution. The harness never changes product "
        "defaults, options or report schema.",
        "",
        "## Evidence files",
        "",
        f"- `samples.jsonl` — all {len(samples)} timed release samples in execution order, with IDs, "
        "scenario/side/copy/round/pair/order, QPC ticks and duration, peak memory, CPU times, affinity, "
        "report path/hash, report timings, summary/evaluations, semantic digest.",
        f"- `probe.jsonl` — all {len(probes)} timed probe rounds and their raw timings; "
        f"`warmups.jsonl` — all {len(warmups)} warmup records.",
        f"- `reports/` — one unmodified release TOML report per timed release sample "
        f"({len(samples)} files, {sum(sample['report_bytes'] for sample in samples)} bytes total); "
        f"`probe-reports/` — {len(probes)} probe reports.",
        "- `environment.json` — complete environment/build/input/protocol/git metadata; "
        "`summary.json` — all aggregated statistics and invariant values (no rounding); "
        "`build/` — configure/build/probe verbose logs and computed flags; "
        "`verification/` — pre-collection unit/e2e records when provided.",
        "- Each raw timed report contains its own `[timings]`; `samples.jsonl` and `probe.jsonl` are "
        "the sample-level raw evidence, so no statistic here is the only retained copy of a run.",
        "",
        "## Limitations",
        "",
        "- No OS cache flush, no privileged ETW/hardware counters, no CPU-frequency pinning/core "
        "isolation, and no claim of a quiet bare-metal lab. Affinity was recorded, not changed; "
        "background load and turbo/frequency behavior may affect individual samples. Results are "
        "specific to this machine/build/artifact.",
        "- Report `build_report` and report publication, input read/hash, TOML parse/decode and "
        "argument parsing are timed only by the separate benchmark-only probe; the release report "
        "does not contain them. The probe is a different executable and its timings are supporting "
        "attribution, not publishable primary wall times. The full publication call cannot be split "
        "further without changing product code.",
        "- `cli_elapsed_ms` is self-reported and intentionally excludes its own publication tail "
        "(elapsed patch, final flush, close, atomic replace) and process startup/teardown; the parent "
        "external wall time is the authoritative whole-process metric. No absolute pass/fail time "
        "threshold is defined by this bundle.",
        "- The harness process APIs are Windows-only; TOML parsing uses Python 3.12 `tomllib`. The "
        "fixture's data-rights status remains unresolved as described above.",
        "",
        "## Decision, conditional candidates, and retention gates",
        "",
        "- **Optimization decision: baseline-only; no optimization landed.** No product/core/CLI "
        "semantics, defaults, options, budgets, diagnostics or report depth were changed. No C1/S1/S2 "
        "(or other) optimization was implemented or claimed.",
    ]
    search_share = summary_data["scenarios"]["warm"]["release_timings_pooled"]["fields"]["search_ms"][
        "median_share_of_external_wall_percent"
    ]
    cal_share = summary_data["scenarios"]["warm"]["release_timings_pooled"]["fields"]["calibration_ms"][
        "median_share_of_external_wall_percent"
    ]
    lines += [
        f"- **What is hot**: the measured search-core stage is clearly the dominant release stage "
        f"(median {summary_data['scenarios']['warm']['release_timings_pooled']['fields']['search_ms']['stats']['median_ms']:.3f} ms; "
        f"median {search_share:.2f}% of external wall in warm, {summary_data['scenarios']['cold']['release_timings_pooled']['fields']['search_ms']['median_share_of_external_wall_percent']:.2f}% in cold). "
        f"Calibration is the next visible core stage (warm median {cal_share:.2f}% of external wall); "
        "report build/publication and CLI read/parse are small supporting-attribution shares. The "
        "probe exposes no single internal search operation, so this M0 evidence alone does not "
        "justify selecting or landing any specific optimization. Any follow-up must be a separate "
        "task with its own measured sub-stage evidence, correctness equivalence and paired A/B/A/A "
        "retention record.",
        "- **Retention rules for any future candidate (from the milestone spec; not thresholds set "
        "here)**: correct on all observable outputs first (both languages' raw costs, normalization, "
        "veto boundary both sides, totals/penalized loss, tie payloads, complete archive/Top-K order, "
        "evaluation counts per generation, stop reason, cancellation at the same checkpoints); main "
        "metric improvement ≥ 3%, above A/A natural noise, faster in ≥ 4/5 pairs, and no reproducible "
        "regression on important non-target cases. Near a threshold, add pairs and an interval; p95 "
        "requires ≥ 100 independent samples. Neutral, within-noise or incorrect results do not enter "
        "defaults; an accepted combination must be re-baselined and benefits are not assumed additive.",
        "",
    ]
    summary_md = "\n".join(lines) + "\n"
    return summary_data, summary_md


# ---------------------------------------------------------------------------------------------
# Command entry point
# ---------------------------------------------------------------------------------------------


def command_run(arguments: argparse.Namespace) -> int:
    script_path = Path(__file__).resolve()
    repo_root = script_path.parents[2]
    cwd = Path(arguments.cwd).resolve() if arguments.cwd else repo_root
    if not cwd.is_dir():
        raise SystemExit(f"working directory does not exist: {cwd}")

    def resolve_path(value: str) -> Path:
        candidate = Path(value)
        return candidate.resolve() if candidate.is_absolute() else (cwd / candidate).resolve()

    run_id = arguments.run_id
    if not re.fullmatch(r"[A-Za-z0-9._-]+", run_id):
        raise SystemExit("run-id must contain only ASCII letters, digits, '.', '_' and '-'")
    exe = resolve_path(arguments.exe)
    probe = resolve_path(arguments.probe)
    config = resolve_path(arguments.config)
    features = resolve_path(arguments.features)
    out = resolve_path(arguments.out) if arguments.out else (cwd / "benchmarks" / "m0" / "results" / run_id).resolve()
    workdir = (
        resolve_path(arguments.work_dir)
        if arguments.work_dir
        else (cwd / "build" / "m0-work" / run_id).resolve()
    )
    for label, path in (("release exe", exe), ("probe exe", probe), ("config", config), ("features", features)):
        if not path.is_file():
            raise SystemExit(f"{label} not found: {path}")
    if out.exists() and any(out.iterdir()):
        raise SystemExit(f"output directory already exists and is not empty: {out}")
    if out == workdir or out in workdir.parents or workdir in out.parents:
        raise SystemExit("--out and --work-dir must not overlap")
    if "\\release\\" not in str(exe).lower():
        raise SystemExit(f"the primary executable must come from a release build path: {exe}")
    if os.name != "nt":
        raise SystemExit("the M0 harness requires Windows process APIs")

    git_state = capture_git(cwd)
    out.mkdir(parents=True, exist_ok=True)
    reports_dir = out / "reports"
    probe_reports_dir = out / "probe-reports"
    build_evidence_dir = out / "build"
    reports_dir.mkdir(exist_ok=True)
    probe_reports_dir.mkdir(exist_ok=True)
    build_evidence_dir.mkdir(exist_ok=True)
    workdir.mkdir(parents=True, exist_ok=True)
    (workdir / "logs").mkdir(exist_ok=True)
    (workdir / "warmup-reports").mkdir(exist_ok=True)
    (workdir / "probe-warmups").mkdir(exist_ok=True)

    config_bytes = config.read_bytes()
    features_bytes = features.read_bytes()
    config_sha256 = sha256_bytes(config_bytes)
    features_sha256 = sha256_bytes(features_bytes)
    if features_sha256 != FIXED_FEATURES_SHA256:
        raise SystemExit(
            "features file SHA-256 differs from the fixed real-derived fixture "
            f"({features_sha256} != {FIXED_FEATURES_SHA256})"
        )
    config_text = config_bytes.decode("utf-8")
    engine_config = parse_engine_section(config_text)
    features_document = tomllib.loads(features_bytes.decode("utf-8"))
    validate_benchmark_config(engine_config)
    gram_counts = summarize_features(features_document)
    config_arg = relative_arg(config, cwd)
    features_arg = relative_arg(features, cwd)

    # Retain optional pre-run evidence logs and verification records.
    log_entries: dict[str, Any] = {}
    build_log_text: str | None = None
    probe_build_log_text: str | None = None
    if arguments.configure_log:
        source = resolve_path(arguments.configure_log)
        log_entries["configure"] = copy_evidence_file(source, build_evidence_dir, "configure-verbose.log")
    if arguments.build_log:
        source = resolve_path(arguments.build_log)
        log_entries["build"] = copy_evidence_file(source, build_evidence_dir, "build-verbose.log")
        build_log_text = source.read_text(encoding="utf-8", errors="replace")
    if arguments.probe_build_log:
        source = resolve_path(arguments.probe_build_log)
        log_entries["probe_build"] = copy_evidence_file(source, build_evidence_dir, "probe-build-verbose.log")
        probe_build_log_text = source.read_text(encoding="utf-8", errors="replace")
    verification: dict[str, Any] = {"provided": False}
    if arguments.verification_dir:
        source = resolve_path(arguments.verification_dir)
        if not source.is_dir():
            raise SystemExit(f"verification directory not found: {source}")
        verification = copy_verification_dir(source, out / "verification")
        verification["provided"] = True
        (out / "verification").mkdir(exist_ok=True)

    # Stage two byte-identical copies of the release executable for the A/A control.
    stage_root = workdir / "stage"
    copy_a = copy_side_executable(exe, stage_root / "A" / "clubmoss.exe")
    copy_b = copy_side_executable(exe, stage_root / "B" / "clubmoss.exe")
    source_exe_sha = sha256_bytes(exe.read_bytes())
    if not (copy_a["sha256"] == copy_b["sha256"] == source_exe_sha):
        raise RuntimeError("A/B staged copies differ from the release executable")
    probe_sha = sha256_bytes(probe.read_bytes())
    side_paths = {"A": Path(copy_a["path"]), "B": Path(copy_b["path"])}

    environment: dict[str, Any] = {
        "run_id": run_id,
        "captured_at_utc": utc_now(),
        "protocol": protocol_description(),
        "git": git_state,
        "harness": {
            "script": str(script_path),
            "script_sha256": sha256_bytes(script_path.read_bytes()),
            "python_version": platform.python_version(),
            "python_implementation": platform.python_implementation(),
            "python_executable": sys.executable,
            "platform": platform.platform(),
        },
        "command_line": {
            "argv": list(sys.argv),
            "cwd": str(cwd),
            "out": str(out),
            "work_dir": str(workdir),
        },
        "inputs": {
            "config": {
                "path_as_passed": config_arg,
                "absolute_path": str(config),
                "bytes": len(config_bytes),
                "sha256": config_sha256,
            },
            "features": {
                "path_as_passed": features_arg,
                "absolute_path": str(features),
                "bytes": len(features_bytes),
                "sha256": features_sha256,
            },
            "effective_config": {
                "format_version": 1,
                "engine": engine_config,
                "config_text": config_text,
                "note": (
                    "full tracked config text is retained here and covered by config SHA-256; "
                    "[engine] was extracted with a small reader because Python tomllib rejects the "
                    "repository parser's multiline inline tables"
                ),
            },
            "effective_gram_counts": gram_counts,
            "fixture_provenance": {
                "readme": "examples/real-bilingual/README.md",
                "readme_sha256": sha256_bytes((cwd / "examples" / "real-bilingual" / "README.md").read_bytes()),
                "status": "real-derived integer counts; data rights unresolved; local research/validation/test use only",
            },
        },
        "executables": {
            "source": {"path": str(exe), "bytes": exe.stat().st_size, "sha256": source_exe_sha},
            "copy_a": copy_a,
            "copy_b": copy_b,
            "probe": {"path": str(probe), "bytes": probe.stat().st_size, "sha256": probe_sha},
        },
        "verification": verification,
        "evidence_logs": log_entries,
        "close": "see summary.json and summary.md for protocol, results, and decision",
    }
    environment.update(capture_os_cpu_environment(cwd))
    environment["power"] = capture_power()
    environment["affinity"] = capture_affinity()
    environment["build"] = extract_build_metadata(build_log_text, probe_build_log_text, cwd)

    # Shared observation state: the first timed cold report defines the semantic reference.
    reference: dict[str, Any] = {}

    def observe_report(report: dict[str, Any]) -> str:
        validate_report(
            report,
            config_sha256=config_sha256,
            features_sha256=features_sha256,
            config_arg=config_arg,
            features_arg=features_arg,
        )
        payload = semantic_payload(report)
        digest = hashlib.sha256(canonical_json(payload).encode("utf-8")).hexdigest()
        if not reference:
            reference.update({"digest": digest, "payload": payload, "report": report})
        elif digest != reference["digest"] or payload != reference["payload"]:
            raise RuntimeError(
                "semantic result changed between samples: "
                f"{digest} != {reference['digest']} (or parsed structures differ)"
            )
        return digest

    def timed_report(sample_id: str, report_path: Path) -> tuple[dict[str, Any], int, str, str]:
        report, report_bytes, report_sha = parse_report_file(report_path)
        digest = observe_report(report)
        return report, report_bytes, report_sha, digest

    samples: list[dict[str, Any]] = []
    probes: list[dict[str, Any]] = []
    warmups: list[dict[str, Any]] = []

    # COLD: first benchmark block, no warmup and no prior same-case invocation.
    for record in build_schedule("cold"):
        report_path = reports_dir / f"{record['sample_id']}.toml"
        report_arg = relative_arg(report_path, cwd)
        result, stdout_text, stderr_text = invoke_process(
            side_paths[record["side"]],
            cli_arguments(config_arg, features_arg, report_arg),
            cwd,
            workdir,
            record["sample_id"],
        )
        if result["exit_code"] != 0:
            raise RuntimeError(f"{record['sample_id']}: exit {result['exit_code']}: {stderr_text}")
        if stdout_text or stderr_text:
            raise RuntimeError(f"{record['sample_id']}: CLI wrote to stdout/stderr: {stdout_text!r} {stderr_text!r}")
        report, report_bytes, report_sha, digest = timed_report(record["sample_id"], report_path)
        timings = report["timings"]
        sample = {
            **record,
            **process_metrics(result),
            "exe": str(side_paths[record["side"]]),
            "exe_sha256": source_exe_sha,
            "report_path": f"reports/{record['sample_id']}.toml",
            "report_bytes": report_bytes,
            "report_sha256": report_sha,
            "semantic_digest": digest,
            "semantic_matches_reference": True,
            "timings": timings,
            "report_summary": report["summary"],
            "report_evaluations": report["evaluations"],
            "report_search": report["search"],
            "report_inputs": report["inputs"],
            "derived": {
                "cli_shell_ms": float(timings["cli_elapsed_ms"]) - float(timings["total_ms"]),
                "outside_cli_elapsed_ms": result["wall_ms"] - float(timings["cli_elapsed_ms"]),
            },
        }
        samples.append(sample)

    if not reference:
        raise RuntimeError("no cold samples were collected")

    # WARM: untimed warmup (2 rounds, alternating order), then 50 timed fresh processes.
    for round_index in range(WARMUP_ROUNDS):
        first_a = round_index % 2 == 0
        order = "A-first" if first_a else "B-first"
        sides = ("A", "B") if first_a else ("B", "A")
        for position_in_pair, side in enumerate(sides, start=1):
            tag = f"warmup-cli-r{round_index:02d}-{side}"
            report_path = workdir / "warmup-reports" / f"{tag}.toml"
            result, stdout_text, stderr_text = invoke_process(
                side_paths[side],
                cli_arguments(config_arg, features_arg, relative_arg(report_path, cwd)),
                cwd,
                workdir,
                tag,
            )
            if result["exit_code"] != 0 or stdout_text or stderr_text:
                raise RuntimeError(f"{tag}: warmup failed: exit {result['exit_code']} {stderr_text!r} {stdout_text!r}")
            report, report_bytes, report_sha, digest = timed_report(tag, report_path)
            warmups.append(
                {
                    "kind": "cli-warmup",
                    "sample_id": tag,
                    "scenario": "warm-warmup",
                    "side": side,
                    "round": round_index,
                    "order": order,
                    "position_in_pair": position_in_pair,
                    "semantic_digest": digest,
                    "semantic_matches_reference": True,
                    "report_bytes": report_bytes,
                    "report_sha256": report_sha,
                    "timings": report["timings"],
                    **process_metrics(result),
                }
            )
    for record in build_schedule("warm"):
        report_path = reports_dir / f"{record['sample_id']}.toml"
        report_arg = relative_arg(report_path, cwd)
        result, stdout_text, stderr_text = invoke_process(
            side_paths[record["side"]],
            cli_arguments(config_arg, features_arg, report_arg),
            cwd,
            workdir,
            record["sample_id"],
        )
        if result["exit_code"] != 0:
            raise RuntimeError(f"{record['sample_id']}: exit {result['exit_code']}: {stderr_text}")
        if stdout_text or stderr_text:
            raise RuntimeError(f"{record['sample_id']}: CLI wrote to stdout/stderr: {stdout_text!r} {stderr_text!r}")
        report, report_bytes, report_sha, digest = timed_report(record["sample_id"], report_path)
        timings = report["timings"]
        sample = {
            **record,
            **process_metrics(result),
            "exe": str(side_paths[record["side"]]),
            "exe_sha256": source_exe_sha,
            "report_path": f"reports/{record['sample_id']}.toml",
            "report_bytes": report_bytes,
            "report_sha256": report_sha,
            "semantic_digest": digest,
            "semantic_matches_reference": True,
            "timings": timings,
            "report_summary": report["summary"],
            "report_evaluations": report["evaluations"],
            "report_search": report["search"],
            "report_inputs": report["inputs"],
            "derived": {
                "cli_shell_ms": float(timings["cli_elapsed_ms"]) - float(timings["total_ms"]),
                "outside_cli_elapsed_ms": result["wall_ms"] - float(timings["cli_elapsed_ms"]),
            },
        }
        samples.append(sample)

    # Supporting probe: 1 untimed warmup + PROBE_ROUNDS timed rounds.
    for warmup_index in range(PROBE_WARMUP_RUNS):
        tag = f"probe-warmup-{warmup_index:02d}"
        report_path = workdir / "probe-warmups" / f"{tag}.toml"
        result, stdout_text, stderr_text = invoke_process(
            probe,
            cli_arguments(config_arg, features_arg, relative_arg(report_path, cwd)),
            cwd,
            workdir,
            tag,
        )
        if result["exit_code"] != 0 or stderr_text:
            raise RuntimeError(f"{tag}: probe failed: exit {result['exit_code']} {stderr_text!r}")
        try:
            probe_json = decode_json(stdout_text)
        except json.JSONDecodeError as error:
            raise RuntimeError(f"{tag}: probe stdout is not JSON: {error}: {stdout_text[:300]!r}") from error
        report, report_bytes, report_sha, digest = timed_report(tag, report_path)
        warmups.append(
            {
                "kind": "probe-warmup",
                "sample_id": tag,
                "scenario": "probe-warmup",
                "side": "probe",
                "semantic_digest": digest,
                "semantic_matches_reference": True,
                "report_bytes": report_bytes,
                "report_sha256": report_sha,
                "timings": report["timings"],
                "probe": probe_json,
                **process_metrics(result),
            }
        )
    for round_index in range(PROBE_ROUNDS):
        sample_id = f"probe-{round_index:02d}"
        report_path = probe_reports_dir / f"{sample_id}.toml"
        result, stdout_text, stderr_text = invoke_process(
            probe,
            cli_arguments(config_arg, features_arg, relative_arg(report_path, cwd)),
            cwd,
            workdir,
            sample_id,
        )
        if result["exit_code"] != 0 or stderr_text:
            raise RuntimeError(f"{sample_id}: probe failed: exit {result['exit_code']} {stderr_text!r}")
        try:
            probe_json = decode_json(stdout_text)
        except json.JSONDecodeError as error:
            raise RuntimeError(f"{sample_id}: probe stdout is not JSON: {error}: {stdout_text[:300]!r}") from error
        expected_probe_keys = (
            "arg_parse_ms",
            "config_read_ms",
            "features_read_ms",
            "config_hash_ms",
            "features_hash_ms",
            "config_parse_ms",
            "features_parse_ms",
            "config_decode_ms",
            "features_decode_ms",
            "run_call_ms",
            "report_build_ms",
            "report_write_ms",
            "probe_total_ms",
            "config_bytes",
            "features_bytes",
            "report_text_bytes",
            "run_stats",
        )
        for key in expected_probe_keys:
            if key not in probe_json:
                raise RuntimeError(f"{sample_id}: probe JSON is missing {key!r}")
        if probe_json["config_bytes"] != len(config_bytes) or probe_json["features_bytes"] != len(features_bytes):
            raise RuntimeError(f"{sample_id}: probe read different input sizes")
        report, report_bytes, report_sha, digest = timed_report(sample_id, report_path)
        stages = probe_stages(probe_json)
        probes.append(
            {
                "kind": "probe",
                "sample_id": sample_id,
                "scenario": "supporting-probe",
                "side": "probe",
                "round": round_index,
                "semantic_digest": digest,
                "semantic_matches_reference": True,
                "report_path": f"probe-reports/{sample_id}.toml",
                "report_bytes": report_bytes,
                "report_sha256": report_sha,
                "timings": report["timings"],
                "probe": probe_json,
                "stages": stages,
                **process_metrics(result),
            }
        )

    # Final collection checks.
    if len(samples) != 4 * SAMPLES_PER_SIDE_PER_SCENARIO:
        raise RuntimeError(f"expected {4 * SAMPLES_PER_SIDE_PER_SCENARIO} timed samples, got {len(samples)}")
    if len(probes) != PROBE_ROUNDS:
        raise RuntimeError(f"expected {PROBE_ROUNDS} timed probes, got {len(probes)}")
    if len(warmups) != WARMUP_ROUNDS * 2 + PROBE_WARMUP_RUNS:
        raise RuntimeError(f"unexpected warmup count {len(warmups)}")
    if len({sample["sample_id"] for sample in samples}) != len(samples):
        raise RuntimeError("duplicate sample IDs")
    for scenario in ("cold", "warm"):
        for side in ("A", "B"):
            count = sum(1 for sample in samples if sample["scenario"] == scenario and sample["side"] == side)
            if count != SAMPLES_PER_SIDE_PER_SCENARIO:
                raise RuntimeError(f"{scenario}/{side}: expected {SAMPLES_PER_SIDE_PER_SCENARIO}, got {count}")
        side_masks = {
            sample["child_process_affinity_mask"]
            for sample in samples
            if sample["scenario"] == scenario
        }
        if len(side_masks) != 1:
            environment.setdefault("observed_child_affinity_masks", {})[scenario] = sorted(
                str(mask) for mask in side_masks
            )

    reference_report = reference["report"]
    reference_digest = reference["digest"]
    environment["inputs"]["effective_search"] = reference_report["search"]
    environment["completed_at_utc"] = utc_now()
    environment["timed_process_counts"] = {
        "release": len(samples),
        "probe": len(probes),
        "warmup": len(warmups),
    }
    environment["cache_state"] = {
        "os_cache_flushed": False,
        "cold": protocol_description()["cold"],
        "warm": protocol_description()["warm"],
        "warmup_runs_cli": WARMUP_ROUNDS * 2,
        "warmup_runs_probe": PROBE_WARMUP_RUNS,
        "correctness_tests_before_collection": True,
    }
    environment["semantic"] = {
        "reference_digest": reference_digest,
        "timed_release_reports": len(samples),
        "probe_reports": len(probes),
        "warmup_reports": len(warmups),
        "all_equal": True,
    }
    environment["artifact_hashes"] = {
        "config_sha256": config_sha256,
        "features_sha256": features_sha256,
        "release_exe_sha256": source_exe_sha,
        "copy_a_sha256": copy_a["sha256"],
        "copy_b_sha256": copy_b["sha256"],
        "probe_exe_sha256": probe_sha,
        "harness_sha256": environment["harness"]["script_sha256"],
    }

    summary_data, summary_md = build_summary(
        run_id, environment, samples, probes, warmups, reference_report, reference_digest
    )

    def write_json(path: Path, value: Any) -> None:
        path.write_text(json.dumps(value, indent=2, ensure_ascii=False, allow_nan=False) + "\n", encoding="utf-8", newline="\n")

    def write_jsonl(path: Path, records: Sequence[dict[str, Any]]) -> None:
        with path.open("w", encoding="utf-8", newline="\n") as handle:
            for record in records:
                handle.write(json.dumps(record, ensure_ascii=False, allow_nan=False) + "\n")

    write_json(out / "environment.json", environment)
    write_json(out / "summary.json", summary_data)
    write_jsonl(out / "samples.jsonl", samples)
    write_jsonl(out / "probe.jsonl", probes)
    write_jsonl(out / "warmups.jsonl", warmups)
    (out / "summary.md").write_text(summary_md, encoding="utf-8", newline="\n")

    print(f"run complete: {run_id}")
    print(f"out: {out}")
    print(f"samples: {len(samples)} release, {len(probes)} probe, {len(warmups)} warmup")
    print(f"semantic digest: {reference_digest}")
    for scenario in ("cold", "warm"):
        for side in ("A", "B"):
            wall = summary_data["scenarios"][scenario]["sides"][side]["wall_ms"]
            peak = summary_data["scenarios"][scenario]["sides"][side]["peak_working_set_bytes"]
            print(
                f"{scenario}/{side}: median wall {wall['median_ms']:.3f} ms, "
                f"IQR {wall['iqr_ms']:.3f} ms, peak WS median {peak['median_bytes'] / 1048576:.3f} MiB"
            )
    return 0


def build_argument_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    subparsers = parser.add_subparsers(dest="command", required=True)
    run_parser = subparsers.add_parser("run", help="collect and summarize one complete M0 baseline run")
    run_parser.add_argument("--run-id", required=True, help="identifier used in artifact paths")
    run_parser.add_argument("--out", default=None, help="new results directory (default: benchmarks/m0/results/<run-id>)")
    run_parser.add_argument("--work-dir", default=None, help="scratch directory (default: build/m0-work/<run-id>)")
    run_parser.add_argument("--cwd", default=None, help="repository worktree root (default: this script's repository)")
    run_parser.add_argument("--exe", default="build/windows/x64/release/clubmoss.exe")
    run_parser.add_argument("--probe", default="build/windows/x64/release/m0_stage_probe.exe")
    run_parser.add_argument("--config", default="benchmarks/m0/config.toml")
    run_parser.add_argument("--features", default="examples/real-bilingual/features.toml")
    run_parser.add_argument("--build-log", default=None, help="verbose default-target build log to retain and parse")
    run_parser.add_argument("--probe-build-log", default=None, help="verbose probe build log to retain and parse")
    run_parser.add_argument("--configure-log", default=None, help="verbose configure log to retain")
    run_parser.add_argument("--verification-dir", default=None, help="directory of pre-collection unit/e2e evidence")
    return parser


def main(argv: Sequence[str] | None = None) -> int:
    parser = build_argument_parser()
    arguments = parser.parse_args(argv)
    if arguments.command == "run":
        return command_run(arguments)
    parser.error(f"unknown command {arguments.command!r}")
    return 2


if __name__ == "__main__":
    raise SystemExit(main())
