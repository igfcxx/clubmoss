# M0 release performance baseline

This directory is the reproducible, benchmark-only tooling for ticket 08. Ticket 08 adds no
optimization and changes no product defaults; it claims no performance win. This directory's
harness, config, probe and docs do not alter product semantics, CLI options, evaluation budgets,
diagnostics, report fields, or report ordering.

The measured baseline is the release behavior of the post-review code at measured commit `dbb7740`,
which includes the review semantics and quality fixes and no ticket-08 optimization. That release
already includes the previously
implemented targeted per-slot extrema calibration from ticket 02 (C1-shaped) and linear membership
find (S2-shaped). Therefore C1 is not a future conditional candidate against this baseline; S1 and
other optimizations remain unimplemented. This is the lead's disposition/clarification of the
existing baseline, not an optimization claim.

The retained baseline is
[`results/2026-12-20-m0-release-baseline/summary.md`](results/2026-12-20-m0-release-baseline/summary.md).
Its measured source commit, raw samples, reports, environment, and decision record live beside
that file. A later optimization must compare against that baseline, not against a mean from this
README.

## Contents

| Path | Purpose |
| --- | --- |
| `bench.py` | Python 3.12 standard-library harness: schedules, runs, measures, validates, archives, and summarizes one complete run. |
| `probe.cpp` | Benchmark-only supporting stage-attribution executable; built from unmodified production core/CLI-adapter sources and existing public entry points. |
| `xmake.lua` | Optional `m0_stage_probe` target, `set_default(false)`; included by the root project so it builds only when named. |
| `config.toml` | Benchmark-only copy of the real-derived fixture config, differing in exactly two engine limits (below). |
| `test_bench.py` | Pure-helper checks for the harness (quantiles, paired deltas, semantic digest, schedule, fixture config/counts). |
| `results/` | Retained raw evidence and summaries; the measured run is under the dated directory. |

Generated build products (`build/`, `.xmake/`) are ignored at the repository root and are not
evidence. Raw reports and environment facts under `results/` are deliberately tracked.

## Fixed workload

The workload is the ticket-07 real-derived bilingual fixture:
`examples/real-bilingual/features.toml` (70,359 bytes; Chinese and English; 30 characters, 256
pairs, 256 bigrams, and 256 trigrams per language, with the fixture's documented `top_n = 256`
cutoff). Raw counts, totals, and `sum_of_counts == retained_occurrences` checks for all eight
tables are recorded in each run's `environment.json` and `summary.md`.

The fixture's integer counts were mechanically derived from two legacy corpus cache payloads.
The raw books and payloads are not committed; provenance hashes and conversion details are in
[`examples/real-bilingual/README.md`](../../examples/real-bilingual/README.md). **Data rights are
unresolved.** The derived counts are for local research, validation, and test use, are not a
production corpus, and are not cleared for redistribution. This benchmark and its evidence
directory do not claim to resolve the licensing question.

`benchmarks/m0/config.toml` is a byte-for-byte copy of the example config except for these two
`[engine]` values:

| Key | Example default | Benchmark value |
| --- | --- | --- |
| `max_epochs` | 5 | 1000 |
| `epoch_stagnation_limit` | 2 | 1000 |

All other engine values (`population_size = 16`, `max_restarts = 0`), and all layout, metric,
weights, limits, and calibration values, are the fixture's originals. The example config and
product defaults were not edited. A unit test in `test_bench.py` asserts the exact two-line
difference; the run records config/features byte sizes and SHA-256 hashes.

The fixed CLI workload is:

```text
--config benchmarks\m0\config.toml
--features examples\real-bilingual\features.toml
--report <run-specific report path>
--seed 0 --budget 4800 --top-k 5
```

`--flaw-penalty` and `--time-limit-ms` are omitted, so both the release and probe reports record
source `default` with `flaw_penalty = 0.01` and `time_limit_ms = 0` (unlimited). The measured
workload therefore reaches `stop_reason = budget_exhausted` after 4,800 search evaluations plus
the calibration evaluations (4,096 with the recorded domain), not a time-limit stop. No time
limit is part of the primary metric.

## Process protocol and schedule

Each scenario (`cold`, `warm`) has **5 rounds × 5 adjacent A/B pairs × 2 sides = 25 timed
processes per side**, hence 50 per scenario and **100 timed release processes** overall. The
harness stages two copies of the same release executable in separate directories:
`stage/A/clubmoss.exe` and `stage/B/clubmoss.exe`. Both are verified to have the same SHA-256 as
the built release executable. This is an A/A control: any apparent side advantage is natural
variation, not a code difference. A/A is not a candidate and never promotes an optimization.

For a given scenario, pair order follows `A-first` when `(round + pair_in_round)` is even and
`B-first` otherwise. The two members of each pair are executed back-to-back as adjacent
processes; round/pair, copy side, logical pair, ordering, position within pair, and global
sequence are recorded in each sample. Across the five rounds every logical pair sees both
orderings; the aggregate split is 13 A-first pairs and 12 B-first pairs. `cold` and `warm` use
disjoint sample IDs (`<scenario>-r<round>-p<pair>-<side>`).

Execution order for a run:

1. **Cold timed block** — 50 fresh processes (25 per side), with no warmup and no earlier run of
   this benchmark case.
2. **CLI warmup** — 4 untimed runs, 2 per side: one round in A→B order and one in B→A order.
3. **Warm timed block** — 50 fresh processes (25 per side), same executable and inputs.
4. **Probe warmup and timed probe block** — 1 untimed probe run, then 7 timed probe processes
   (the probe supports stage attribution only).

Warmups are kept in `warmups.jsonl` and excluded from every timed statistic. They must exit 0 and
produce the same semantic result as the timed samples.

**Cache-state wording.** Every sample is a fresh child process; there is no persistent search
cache across processes. “Cold” means the first timed benchmark block with no warmup or prior
same-case invocation. The unprivileged harness **does not flush the OS file or loader cache** and
does not claim the whole cold block is truly cache-cold: build staging, the pre-collection
correctness tests (which invoke the release CLI on other configurations), and the staging copies
can warm OS caches. “Warm” means after the untimed warmups; OS caches are still not flushed. No
privileged cache-drop, ETW, hardware-counter, or CPU-isolation step is used.

## Measurements and statistics

- **Primary metric — parent process wall time.** `bench.py` calls Windows
  `QueryPerformanceCounter` immediately before `CreateProcessW` and again immediately after
  `WaitForSingleObject` returns for the exited child. `wall_ms = (end_tick − begin_tick) ×
  1000 / frequency`. This includes process startup/loading, all CLI work, report publication,
  and exit signaling. It excludes the harness's post-exit report parsing, validation, hashing,
  logging, and statistics, and excludes the timed interval's earlier file-open work (the stdout
  and stderr files are opened before the start tick). Raw QPC ticks and frequency are kept per
  sample.
- **Peak memory.** `GetProcessMemoryInfo(...).PeakWorkingSetSize` is read from the still-valid
  child process handle after exit. Samples also keep working-set at query, page-fault count,
  peak pagefile usage, private usage, user/kernel process times, and the child affinity mask.
  Peak working set is reported in bytes in JSON and MiB in Markdown (1 MiB = 1,048,576 bytes).
- **Success requirements.** Every timed and untimed CLI/probe exit code must be 0; the release
  CLI must write nothing to stdout or stderr; the report must exist, parse, and pass all checks
  below. Per-process stdout/stderr logs live in the scratch work directory; empty CLI logs are
  removed. A process timeout (600 s) terminates the child and fails the run.
- **Dispersion.** `bench.py` reports n, median, Q1, Q3, IQR, min, max, unscaled MAD (median
  absolute deviation from the sample median), and mean. Quantiles use R-7 linear interpolation
  at `h = (n − 1)p`.
- **A/A paired change.** For each adjacent pair, `Δ% = (A − B) / A × 100`; positive means A took
  longer (B was faster). The summary reports the median, Q1/Q3, IQR, min/max, MAD, A-faster /
  B-faster / tie counts, the number of pairs with `|Δ%| ≥ 3%`, and separate A-first/B-first
  groups. `|Δ%| ≥ 3%` is descriptive context for the later retention rule, **not** a pass/fail
  threshold, and no absolute time threshold is defined. `summary.json` retains all per-pair
  changes and allows reanalysis; raw per-sample values are never replaced by aggregates.
- **Affinity/threading.** Affinity is recorded, not set. The core/CLI is single-threaded and the
  harness invokes one child at a time; relevant parallel-environment variables are recorded as
  set or `<unset>`. CPU model/logical count, memory, power plan, AC state, OS build, compiler,
  linker, flags, and xmake version are captured in `environment.json`.

No single statistic is the only retained observation: every report, sample timing, and raw
process metric is kept.

## Stage attribution

The layers are nested, not a flat additive budget:

1. **External wall time (primary)** contains everything below, plus loader/startup/scheduling,
   the publication tail excluded from `cli_elapsed_ms`, and exit signaling.
2. **`cli_elapsed_ms`** is the release CLI's self-timer: top of `wmain` until the complete report
   body has been written to the temp file and flushed once. It excludes patching the
   self-referential elapsed field, the final flush, close, atomic replace/write-through, and
   process teardown. It includes argument parsing, input read/hash, parse/decode, the whole core
   run, report construction, and the temp-file write/first flush.
3. **`total_ms` = five disjoint release core stages**: `validation_problem_ms`
   (problem/validation), `calibration_ms`, `baseline_ms` (QWERTY baseline evaluation),
   `search_ms` (search core only), and `ranking_finalization_ms` (baseline ranking, candidate
   filtering/deduplication, result assembly). These sum to `total_ms`; they sit inside
   `cli_elapsed_ms`, not beside it.
4. **Release-derived shell values**: `cli_shell_ms = cli_elapsed_ms − total_ms` and
   `outside_cli_elapsed_ms = external_wall_ms − cli_elapsed_ms`. They are derived from the same
   sample and are not independently timed stages.
5. **Supporting probe stages (separate executable, non-default target)**: see below. They are
   never substituted for release report fields or external wall time.

`summary.md` has one pooled release table per scenario (A+B, n=50) with median, IQR/min–max,
and the median of per-sample shares of external wall for each field. Shares are not sums and
must not be added across layers. `summary.json` has per-side and pooled statistics, including
CPU time and page-fault summaries.

### Benchmark-only probe

`m0_stage_probe` links the unmodified `clubmoss_core` static library and these existing CLI
adapter sources: `args/args.cpp`, `io/toml.cpp`, `io/decoders.cpp`, `report/report.cpp`, and
`report/writer.cpp`. `probe.cpp` only mirrors the local `main.cpp` file reader/path adapter,
supplies `RunRequest`/`ReportContext`, and wraps existing calls with `steady_clock` timestamps
in the benchmark executable. It does not edit or instrument production sources and its timings
are not a release build. It is built only when named:
`xmake build -v -y m0_stage_probe`.

Probe stage rows (median of the 7 timed rounds; raw per-file fields also in `probe.jsonl`):

| Probe stage | Boundary / meaning |
| --- | --- |
| `args_parse_ms` | `parse_args(argc, argv)` only (the probe takes `char**`; release wide-argv conversion is not in this probe). |
| `input_read_ms` | `config_read_ms + features_read_ms`, read via the same ifstream/rdbuf pattern as the CLI. |
| `input_hash_ms` | `config_hash_ms + features_hash_ms`, SHA-256 of the raw input text. |
| `toml_parse_ms` | `config_parse_ms + features_parse_ms`, `parse_toml` for each input. |
| `decode_ms` | `config_decode_ms + features_decode_ms`, `decode_config`/`decode_features`. |
| `core_run_ms` | One public `run(request, hooks)` call; raw probe JSON also retains the nested `RunStats`. |
| `report_build_ms` | `build_report`: in-memory report model and TOML formatting/encoding. |
| `report_write_ms` | The whole public `write_report_atomically`: temp create, full body write, first flush, elapsed sample/patch, final flush, close, atomic replace/write-through. This fuses the CLI-reported write portion with its unmeasured tail; it cannot be split at the existing boundary. |
| `probe_internal_total_ms` | Top of the probe's `main` through return from `write_report_atomically`, before printing the JSON line. |
| `residual_ms` | `probe_internal_total_ms` minus the sum of the eight disjoint rows above. |

Probe absolute times are supporting context and do not replace the release baseline. The probe
exposes no individual operation inside the search core, so the baseline supports a stage-level
hotspot decision, not a preselected search algorithm.

## Correctness checks and semantic digest

Every timed release report (100), timed probe report (7), and warmup report is parsed with
Python 3.12 `tomllib` and compared as a full parsed structure with the first timed cold report.
The harness fails on any difference. It also asserts:

- `format_version = 1`; both input SHA-256 values equal the actual config/features files; the
  recorded `inputs.config_path` / `inputs.features_path` equal the relative paths passed;
- search `seed = 0`, `seed_source = command-line`, `evaluation_budget = 4800` and source
  `command-line`, `top_k = 5` and source `command-line`, default `flaw_penalty = 0.01` and
  default `time_limit_ms = 0`;
- engine config is exactly the benchmark values (`population_size = 16`, `max_epochs = 1000`,
  `epoch_stagnation_limit = 1000`, `max_restarts = 0`);
- `stop_reason = budget_exhausted`, `feasible_count = requested_k = 5`; search evaluations
  equal 4800 (the full budget); calibration evaluations equal
  `calibration.evaluations_used`; archive inserted + duplicate equals search evaluations; five
  candidates with strictly increasing integer ranks and all feasible; baseline present;
- all seven `[timings]` fields exist and are finite non-negative numbers; the five core stages
  sum to `total_ms` within a small floating-point tolerance.

The semantic digest is SHA-256 over UTF-8 canonical JSON (sorted keys, compact separators) of
the parsed report after removing **only** `inputs.config_path`, `inputs.features_path`, and the
whole `[timings]` table. It covers input SHA-256 values, search parameters, engine config,
summary counts/order, full calibration slots and bounds, baseline and every candidate layout,
per-language raw/normalized/contribution/veto values, ranks, and total scores. The probe writes
its report through the same production report model, and all probe reports were checked against
the release reference digest. The actual digest and candidate summary are recorded in the run's
summary; raw reports remain the primary evidence.

## Running

Requirements: Windows x64 with the MSVC toolchain configured for this repository, xmake, and
Python 3.12+ (stdlib only; `tomllib`; the retained run used the bundled 3.12 interpreter). Paths
below are from the worktree root in PowerShell. Local `TEMP`/`TMP` keeps compiler temporaries
inside the workspace; they are ignored generated state.

```powershell
$env:TEMP = Join-Path $PWD 'build\tmp'; $env:TMP = $env:TEMP
xmake f -c -m release -y
xmake build -v -y
xmake build -v -y m0_stage_probe
xmake run unit_tests_core
xmake run e2e_tests_cli
python -m unittest discover -s benchmarks/m0 -p "test_*.py" -v

python benchmarks\m0\bench.py run `
  --run-id 2026-12-20-m0-release-baseline `
  --out benchmarks\m0\results\2026-12-20-m0-release-baseline `
  --work-dir build\m0-work\2026-12-20-m0-release-baseline `
  --build-log build\build-verbose.log `
  --probe-build-log build\probe-build-verbose.log `
  --configure-log build\configure-verbose.log `
  --verification-dir build\verification
```

The three log arguments and `--verification-dir` are optional for ad-hoc runs; when supplied,
the logs and verification records are copied into the evidence directory and the summary
embeds the verification record. Without them the environment records explicit metadata gaps.
The harness defaults are the release `clubmoss.exe`, optional `m0_stage_probe.exe`, the
benchmark config, and the real-derived features fixture; `--exe`, `--probe`, `--config`,
`--features`, and `--cwd` override them. It refuses a non-`release` executable path, an existing
non-empty output directory, overlapping output/work directories, a features file with a
different SHA-256, and any failed or divergent sample. It writes the output directory only after
capturing the measured source state, so that state describes the measured code commit before
the results are added.

The retained evidence is produced in two commits: the harness/config/docs/tests commit is the
measured source commit (its hash is recorded in the run), and a following evidence-only commit
adds `results/<run-id>/`. The results directory records that the source worktree was tracked-
clean at capture; generated `build/`/`.xmake/` are ignored. Do not rebuild between committing
the measured source and collecting the evidence if the recorded executable hashes are to match.

## Evidence retention

Each `results/<run-id>/` directory contains:

| File/directory | Contents |
| --- | --- |
| `summary.md` | Human-readable baseline: primary medians/peaks, A/A paired change, stage tables, environment, correctness invariants, limitations, decision/retention gates. |
| `summary.json` | All aggregated statistics with full precision, per-pair changes, protocol, and semantic/reference data. |
| `samples.jsonl` | All 100 timed release samples in execution order: sample/scenario/side/round/pair/order IDs, QPC ticks/frequency/wall, peak and endpoint memory, CPU times, affinity, report path/bytes/SHA-256, report timings, report summary/evaluations/search/inputs, derived shell durations, semantic digest. |
| `probe.jsonl` | All 7 timed probe samples: process metrics, semantic digest/report hash, raw probe JSON fields, and derived probe stages. |
| `warmups.jsonl` | All 5 untimed warmup records (2 CLI rounds × 2 sides + 1 probe warmup), kept but excluded from timed statistics. |
| `reports/` | One unmodified release TOML report per timed sample (100 files). |
| `probe-reports/` | Seven unmodified probe reports. |
| `environment.json` | Measured source git state/commands, harness hash, exact argv/cwd, OS/CPU/memory/power/affinity/parallel-env facts, compiler/linker/build flags/standard probe lines, build logs metadata, config text + effective engine/search, fixture gram counts/provenance, executable/copy hashes, protocol, cache state, and verification details. |
| `build/` | Copies of verbose configure, default-target build, and probe-build logs, plus parsed build metadata. |
| `verification/` | Pre-collection unit/e2e records and summary (when `--verification-dir` is supplied). |

## Limitations and decision

- This is a baseline, not an optimization result. It records both cold and warm **process-level**
  wall time plus stage attribution and A/A noise; it does not claim a cache-cold lab environment.
  There is no OS cache flush, CPU-frequency pinning/core isolation, ETW, or hardware-counter
  capture. Affinity was recorded but not changed. Background activity/frequency changes can
  produce outliers; raw samples are preserved and medians/IQRs are reported, not discarded.
- The harness uses Windows process APIs and is not a portable benchmark. Probe stages are a
  separate benchmark-only executable and coarser than the release's own timers; the writer tail
  cannot be separately isolated without changing production code. `cli_elapsed_ms` is a
  self-timer, so external parent-measured wall time is the authoritative end-to-end metric.
- Results are specific to this machine, toolchain, release artifact, fixture, and fixed budget.
  The fixture's source-data rights remain unresolved; no license is claimed.
- **Disposition from this baseline:** ticket 08 adds no optimization, changes no defaults and
  claims no win. The measured release already includes preexisting targeted per-slot extrema
  calibration from ticket 02 (C1-shaped) and linear membership find (S2-shaped). Thus C1 is not a
  future conditional candidate against this baseline; S1 and other optimizations remain
  unimplemented. The measured hotspot is the release search-core stage, with calibration next;
  only a separate candidate task that first produces stage-specific evidence may explore a
  search-core optimization. Any candidate must satisfy the milestone retention
  gates: strict equivalence on all observable outputs, main-metric improvement at least 3%,
  above A/A natural noise, faster in at least 4 of 5 preserved alternating A/B pairs, and no
  reproducible non-target regression. Near a threshold, add pairs and an interval; p95 requires
  at least 100 independent samples. A neutral, within-noise, or incorrect candidate does not
  enter defaults. Any accepted combination is re-baselined and benefits are not assumed additive.
  No absolute time threshold or promise that any candidate lands is made here.
