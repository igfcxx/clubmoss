# Clubmoss M0 release performance baseline — `2026-12-20-m0-release-baseline`

**Decision: baseline-only; no optimization landed.** This ticket establishes an uninstrumented release-binary baseline and evidence bundle only. Default computational semantics, defaults, options, report schema, and the evaluation budget are unchanged. C1, S1, S2 and the other conditional candidates are **not implemented** here.

## Scope and protocol

- **Measured source**: branch `feat/08-performance-baseline`, commit `d7a629dc7123ffa8a268feab71d343130aece9824a0f918a260baa68262f9514` — chore(bench): add reproducible m0 release baseline harness. Tracked worktree state at capture: clean (empty `git status --porcelain --untracked-files=no`). This results directory was created after that capture and is added by the immediately following evidence-only commit; the measured code commit and evidence commit are distinct.
- **Primary executable**: the release target `clubmoss`, built from the measured commit; `583680` bytes, SHA-256 `519e780a5cfe9e056b8841db81940d52f524808344d2424d12a681a1d76706be`. Copies A and B are separate files with the same SHA-256 (`519e780a5cfe9e056b8841db81940d52f524808344d2424d12a681a1d76706be`), giving an A/A same-version control. The report digest is not affected by copy selection.
- **Workload**: fixed real-derived bilingual fixture `examples/real-bilingual/features.toml` (70,359 bytes, 30 chars / 256 pairs / 256 bigrams / 256 trigrams per language; derived integer counts, **data rights unresolved** — see caveat below) and benchmark-only config `benchmarks/m0/config.toml` (derived from `examples/real-bilingual/config.toml`; only `[engine] max_epochs` 5→1000 and `epoch_stagnation_limit` 2→1000 differ). CLI arguments: `--seed 0 --budget 4800 --top-k 5`; flaw penalty and time limit are omitted, so the report records default `flaw_penalty = 0.01` and `time_limit_ms = 0` (unlimited).
- **Process protocol**: every timed sample is a fresh `clubmoss.exe` child process. COLD = the first benchmark block, with no warmup and no prior same-case invocation; WARM = fresh processes for the same binary and inputs after untimed warmup. **OS file and loader caches were not flushed** (unprivileged harness); no claim is made that the first cold samples are truly cache-cold, and the correctness tests run before collection may already have warmed the loader and fixture pages.
- **Samples**: 5 rounds × 5 adjacent A/B pairs per round × 2 sides = 25 timed processes per side per scenario; 100 timed release processes in total. Pair order rotates by `(round + pair_in_round)`: A-first when even, B-first otherwise, so every logical pair sees both orderings across rounds. Every A and B pair member is adjacent in execution order.
- **Warmup (not samples)**: 2 CLI warmup rounds × 2 sides = 4 untimed CLI runs (A→B then B→A), then 1 untimed probe run before the timed probe rounds. All warmup runs are recorded separately in `warmups.jsonl` and excluded from every statistic.
- **Primary metric**: parent-measured process wall time using Windows `QueryPerformanceCounter` immediately before `CreateProcessW` through immediately after `WaitForSingleObject` returns; this includes process startup, the complete CLI work, report publication and exit-signaling, and excludes parent report parsing/harness work. Sampled QPC ticks and frequency are kept in every raw sample.
- **Peak memory**: Win32 `GetProcessMemoryInfo(...).PeakWorkingSetSize` on the still-valid child process handle after exit. Raw samples also keep working set at query, page-fault count, peak pagefile usage, private usage, user/kernel CPU time and process affinity mask.
- **Dispersion**: median, Q1, Q3, IQR, min–max and unscaled MAD (median absolute deviation). Quantiles use R-7 linear interpolation at `h = (n−1)p`. Paired change is `(A−B)/A × 100%` for each adjacent A/B pair; positive means B was faster (A took longer).
- **Correctness**: every raw report is kept under `reports/`; semantic equality and invariants are checked on every sample (see below).

## Primary result: process wall time and peak working set

| Scenario | Side | n | Wall median (ms) | Wall IQR (Q1–Q3) ms | Wall min–max ms | Wall MAD ms | Peak WS median (MiB) | Peak WS IQR (Q1–Q3) MiB | Peak WS min–max MiB |
|---|---|---|---|---|---|---|---|---|---|
| cold | A | 25 | 430.662 | 14.239 (426.490–440.729) | 424.564–505.044 | 4.521 | 9.461 | 0.039 (9.449–9.488) | 9.422–9.980 |
| cold | B | 25 | 431.672 | 9.731 (427.418–437.148) | 423.899–535.607 | 4.970 | 9.473 | 0.027 (9.457–9.484) | 9.434–9.988 |
| warm | A | 25 | 438.375 | 22.955 (432.449–455.404) | 422.898–475.621 | 7.151 | 9.469 | 0.016 (9.465–9.480) | 9.434–9.500 |
| warm | B | 25 | 445.463 | 23.581 (432.305–455.886) | 425.119–504.626 | 11.697 | 9.461 | 0.023 (9.445–9.469) | 9.422–9.496 |

Raw peak working set is recorded in bytes; the table converts with 1 MiB = 1,048,576 bytes. Full mean/MAD/CPU/page-fault summaries are in `summary.json` and every sample is in `samples.jsonl`.

### A/A paired change and natural variation

| Scenario | Pairs | Median Δ% | IQR Δ% (Q1–Q3) | Min–max Δ% | MAD Δ% | A faster / B faster / ties | Pairs with |Δ%| ≥ 3% |
|---|---|---|---|---|---|---|---|
| cold | 25 | -0.235 | 3.096 (-1.472–1.624) | -6.052–6.751 | 1.549 | 16/9/0 | 5 |
| warm | 25 | 0.371 | 6.339 (-4.040–2.299) | -11.101–5.620 | 3.848 | 11/14/0 | 14 |

Δ = `(A−B)/A × 100%`; A faster means A's absolute wall time was lower. Order split:

- cold: A-first pairs n=13, median Δ -0.987%; B-first pairs n=12, median Δ -0.138%.
- warm: A-first pairs n=13, median Δ 1.821%; B-first pairs n=12, median Δ -1.090%.

Because A and B are byte-identical copies of the same release executable (same SHA-256), the faster-side counts, paired-change spread and any sign preference are **natural process/machine variation**, not evidence that one copy is faster. The |Δ| ≥ 3% column is context for the later retention rule; it is not a pass/fail threshold and no A/A pair is used to promote an optimization.

## Stage attribution (nested layers; do not add across sources)

The layers below are explicitly nested, not a flat sum:

1. **External wall time (parent, primary)** — `QueryPerformanceCounter` around `CreateProcessW`/`WaitForSingleObject`. It contains everything below plus loader/startup, scheduling, the publication tail excluded from `cli_elapsed_ms`, and exit signaling.
2. **`cli_elapsed_ms` (release report)** — starts at the top of `wmain` (before wide-argv conversion and argument parsing) and ends when the complete report body has been written to the temp file and flushed once. It **excludes** patching the self-referential elapsed field, the final flush, close, atomic replace/write-through, and process teardown. It includes argument parsing, input read/hash, TOML parse/decode, the whole core `run`, report build, and temp-file write + first flush.
3. **`total_ms` = five disjoint core stages (release report `[timings]`)** — `validation_problem_ms` (problem construction + search-param validation), `calibration_ms`, `baseline_ms` (QWERTY baseline evaluation), `search_ms` (search core only), and `ranking_finalization_ms` (baseline ranking, candidate filtering/deduplication, result assembly). `total_ms` spans the same start/end points, so these five sum to `total_ms` within floating-point hair; they are nested inside `cli_elapsed_ms`, not additional to it.
4. **Release-derived shell layers** — `cli_elapsed_ms − total_ms` is the non-core shell inside the self-timer (argv/args, read/hash/parse/decode, report build, temp write + first flush, plus unmeasured overhead); `external_wall_ms − cli_elapsed_ms` is outside the self-timer (process creation/loader before `wmain`, the excluded publication tail, and teardown). These are arithmetic derivations from the same release sample.
5. **Benchmark-only probe (supporting attribution only)** — a separate non-default executable built from the same unmodified core library and CLI adapter sources. It is not the release CLI and its absolute timings are never used as the primary baseline. It times already-existing calls: `parse_args`, the CLI-style read+`sha256`, `parse_toml`, `decode_config`/`decode_features`, `run`, `build_report`, and `write_report_atomically`. `report_build_ms` covers in-memory report model construction + TOML formatting/encoding only; `report_write_ms` covers the entire atomic writer (temp create, full body write, first flush, elapsed sampling/patch, final flush, close, atomic replace/write-through) — it fuses the part inside `cli_elapsed_ms` with the excluded tail and cannot be split at the existing public boundary. Probe timings come from separate runs of a different executable and must not be added to release-sample numbers.

### Release report `[timings]` — cold (A+B pooled, n=50)

| Field | Source / zone | Median ms | IQR ms (Q1–Q3) | Min–max ms | Median share of external wall % |
|---|---|---|---|---|---|
| external_wall_ms (parent, primary) | parent QPC | 430.714 | 12.497 (426.872–439.369) | 423.899–535.607 | 100.000 |
| validation_problem_ms | release report | 0.952 | 0.039 (0.933–0.972) | 0.892–1.672 | 0.22 |
| calibration_ms | release report | 37.282 | 1.214 (37.015–38.228) | 36.671–49.154 | 8.68 |
| baseline_ms | release report | 0.087 | 0.006 (0.084–0.090) | 0.082–0.154 | 0.02 |
| search_ms | release report | 344.429 | 9.872 (341.694–351.566) | 337.269–375.202 | 80.01 |
| ranking_finalization_ms | release report | 0.007 | 0.002 (0.007–0.009) | 0.006–0.013 | 0.00 |
| total_ms | release report | 382.670 | 11.394 (379.829–391.223) | 376.254–423.434 | 88.99 |
| cli_elapsed_ms | release report | 402.021 | 11.868 (398.814–410.683) | 394.971–442.192 | 93.41 |
| cli_shell_ms | derived; cli_elapsed_ms − total_ms | 18.928 | 0.251 (18.792–19.043) | 7.626–25.919 | 4.40 |
| outside_cli_elapsed_ms | derived; external_wall_ms − cli_elapsed_ms | 28.469 | 0.840 (28.182–29.021) | 27.681–93.415 | 6.59 |

Shares are the median of per-sample ratios, not the ratio of medians. Rows are nested layers or alternative views; shares are not additive across the whole table. The five core stage rows are mutually disjoint and lie inside `total_ms` / `cli_elapsed_ms` / external wall.

### Release report `[timings]` — warm (A+B pooled, n=50)

| Field | Source / zone | Median ms | IQR ms (Q1–Q3) | Min–max ms | Median share of external wall % |
|---|---|---|---|---|---|
| external_wall_ms (parent, primary) | parent QPC | 440.602 | 23.424 (432.341–455.765) | 422.898–504.626 | 100.000 |
| validation_problem_ms | release report | 0.951 | 0.039 (0.933–0.972) | 0.897–1.431 | 0.22 |
| calibration_ms | release report | 38.315 | 2.956 (36.962–39.918) | 36.655–45.984 | 8.62 |
| baseline_ms | release report | 0.087 | 0.004 (0.086–0.089) | 0.083–0.125 | 0.02 |
| search_ms | release report | 354.193 | 19.373 (345.846–365.219) | 337.426–407.170 | 80.13 |
| ranking_finalization_ms | release report | 0.008 | 0.003 (0.007–0.009) | 0.006–0.016 | 0.00 |
| total_ms | release report | 393.570 | 22.461 (384.924–407.385) | 375.164–454.190 | 89.03 |
| cli_elapsed_ms | release report | 410.974 | 23.122 (403.303–426.424) | 393.098–472.985 | 93.32 |
| cli_shell_ms | derived; cli_elapsed_ms − total_ms | 18.978 | 0.376 (18.783–19.159) | 7.348–20.408 | 4.30 |
| outside_cli_elapsed_ms | derived; external_wall_ms − cli_elapsed_ms | 29.325 | 1.481 (28.877–30.358) | 28.079–37.681 | 6.68 |

Shares are the median of per-sample ratios, not the ratio of medians. Rows are nested layers or alternative views; shares are not additive across the whole table. The five core stage rows are mutually disjoint and lie inside `total_ms` / `cli_elapsed_ms` / external wall.

### Supporting probe stage attribution (n=7 timed rounds; separate non-default probe executable)

| Probe field | Boundary measured | Median ms | IQR ms (Q1–Q3) | Min–max ms | Median share of probe internal total % |
|---|---|---|---|---|---|
| args_parse_ms | parse_args only (probe `main(char**)`; no wide-argv conversion) | 0.010 | 0.000 (0.010–0.010) | 0.009–0.010 | 0.00 |
| input_read_ms | config + features read (ifstream/rdbuf, same pattern as CLI local reader) | 0.572 | 0.047 (0.561–0.607) | 0.557–0.644 | 0.14 |
| input_hash_ms | SHA-256 of raw config + features text | 0.286 | 0.007 (0.283–0.290) | 0.283–0.293 | 0.07 |
| toml_parse_ms | parse_toml(config) + parse_toml(features) | 2.681 | 0.056 (2.647–2.703) | 2.626–2.718 | 0.66 |
| decode_ms | decode_config + decode_features | 1.150 | 0.041 (1.133–1.174) | 1.121–1.227 | 0.28 |
| core_run_ms | one clubmoss::run call (nested stage split: see release table; raw probe keeps RunStats) | 384.582 | 4.743 (381.780–386.523) | 376.362–403.675 | 94.78 |
| report_build_ms | build_report: in-memory report model + TOML formatting/encoding | 0.128 | 0.006 (0.124–0.130) | 0.122–0.161 | 0.03 |
| report_write_ms | whole write_report_atomically: temp create/write/first flush + elapsed patch + final flush/close/atomic replace | 16.424 | 0.335 (16.299–16.633) | 16.176–16.659 | 4.03 |
| probe_internal_total_ms | top of probe main → write_report_atomically returns (before stdout JSON printing) | 405.761 | 4.510 (403.214–407.724) | 397.475–425.200 | 100.00 |
| residual_ms | probe_internal_total_ms − sum of the eight disjoint rows above | 0.003 | 0.000 (0.003–0.003) | 0.003–0.004 | 0.00 |

The probe's own external wall median is 431.979 ms and its peak working-set median is 9.414 MiB; both are supporting context only. `probe.jsonl` also retains per-file read/hash/parse/decode fields and the probe's nested RunStats values. Because the probe is a different executable and harness, its absolute values should be used to locate adapter cost, not as a substitute for release report fields or the parent-measured release wall time.

## Correctness consistency and semantic digest

- All **100** timed release reports, **7** timed probe reports and **5** warmup reports were parsed and are semantically identical to the reference report. The digest is the same for every sample.
- **Semantic digest (SHA-256)**: `a8771e60fc956316dcd37cd72dbb425f72ff21e40e4823abbda2bbe0212ed190`
- Digest construction: parse TOML, remove only `inputs.config_path`, `inputs.features_path`, and the whole `[timings]` table, serialize the remaining structure as sorted-key compact JSON (UTF-8), then SHA-256. Input SHA-256 values, format version, search parameters, all calibration slots and bounds, summary/stop reason, evaluation counts, baseline, every candidate layout and per-language cost/normalized/contribution/veto values, ranks and order are inside the digest. Raw sample reports are archived under `reports/` and `probe-reports/`; the harness also compares the parsed semantic structures for equality (not only the digest).
- **Full budget reached**: stop reason `budget_exhausted`, search evaluations `4800`, calibration evaluations `4096`, epochs `299`, restarts `0`, requested K `5`, feasible count `5`.
- **Result invariants**: calibration domain `6f90c1353ddd3d1d58e68c12b4f8a99e099db4fb7db6676b2632d618ad1be359`, algorithm_version `1`, numeric_policy_version `1`, calibration seed `4849344642024428371`, calibration evaluation budget `1024`; archive inserted/duplicate/evicted `4048/752/0`, truncated `False`, best loss `0.22370012119796642`; QWERTY baseline feasible `True`, rank `6`, total score `1.9346751435345602`.
- **Candidate summary (order and ranks are semantic)**:

| Candidate rank | Feasible | Total score | Violation count |
|---|---|---|---|
| 1 | True | 0.22370012119796642 | 0 |
| 2 | True | 0.2250527175977028 | 0 |
| 3 | True | 0.22642614788658644 | 0 |
| 4 | True | 0.22713170244521685 | 0 |
| 5 | True | 0.22717147165534915 | 0 |

The baseline and all candidates' complete layouts, six raw/normalized/contribution values per candidate, veto entries and ranks are in the raw reports; they are all covered by the semantic digest above.

### Correctness verification record (run before collection)

```text
M0 ticket 08 - pre-collection verification

Worktree: D:\Projects\clubmoss\.worktrees\impl-08
Branch: feat/08-performance-baseline
Measured source commit: d7a629dc7123ffa8a268feab71d343130aece9824a0f918a260baa68262f9514
Release build: clean (generated build/ and .xmake/ removed before configure)
TEMP/TMP for build and tests: build\tmp

Command                                                        Exit  Result
xmake f -c -m release -y -v                                    0     release configured (xmake v3.1.1+HEAD.3ba37a0d4; MSVC 19.43.34808)
xmake build -v -y                                              0     default targets built; build ok in 19.766s
xmake build -v -y m0_stage_probe                               0     optional probe built; build ok in 3.875s
xmake run unit_tests_core                                      0     doctest: 123 test cases passed, 0 failed; 39450 assertions passed
xmake run e2e_tests_cli                                        0     doctest: 23 test cases passed, 0 failed; 6009 assertions passed
python -m unittest discover -s benchmarks/m0 -p test_*.py -v   0     Python harness helper tests: 10 tests passed

Logs in this directory:
  unit_tests_core.log, e2e_tests_cli.log, benchmark_helper_tests.log
  and the matching .exit.txt files.

Default build outputs (the default build did not build the optional probe):
  clubmoss.exe         583680 bytes  SHA-256 519e780a5cfe9e056b8841db81940d52f524808344d2424d12a681a1d76706be
  clubmoss_core.lib   4215842 bytes
  e2e_tests_cli.exe    936960 bytes
  unit_tests_core.exe 1396224 bytes
Optional probe output:
  m0_stage_probe.exe   577024 bytes  SHA-256 a56b896d2ef09dfeeab6009f40dc04004cca911f8453cd717657d9c9687f240d

Build flags observed in build-verbose.log for src\cli\main.cpp:
  -c -nologo -MD -W3 -O2 -std:c++latest -Isrc /EHsc -DNDEBUG
Compiler requested cxx26; xmake probe rejected -std:c++26 and selected -std:c++latest.

These checks ran before the retained benchmark collection. Benchmark collection uses these same release/probe artifacts and does not rebuild them.
```

Full verification logs are retained under `verification/` (`benchmark_helper_tests.exit.txt`, `benchmark_helper_tests.log`, `e2e_tests_cli.exit.txt`, `e2e_tests_cli.log`, `summary.txt`, `unit_tests_core.exit.txt`, `unit_tests_core.log`).

## Environment, build, and inputs

| Fact | Recorded value |
|---|---|
| Measured source commit | `d7a629dc7123ffa8a268feab71d343130aece9824a0f918a260baa68262f9514` (branch `feat/08-performance-baseline`) |
| Tracked worktree state at capture | clean (`git status --porcelain=v1 --untracked-files=no` empty) |
| Build mode / product target | release / `clubmoss` (core static lib `clubmoss_core`) |
| xmake version | xmake v3.1.1+HEAD.3ba37a0d4, A cross-platform build utility based on Lua |
| Compiler | 19.43.34808; `C:\\Program Files (x86)\\Microsoft Visual Studio\\2022\\BuildTools\\VC\\Tools\\MSVC\\14.43.34808\\bin\\HostX64\\x64\\cl.exe` |
| Linker | 14.43.34808.0; `C:\\Program Files (x86)\\Microsoft Visual Studio\\2022\\BuildTools\\VC\\Tools\\MSVC\\14.43.34808\\bin\\HostX64\\x64\\link.exe` |
| C++ standard | requested `cxx26` (xmake `set_languages`); actual compile flag `-std:c++latest` |
| Release compile flags (src/cli/main.cpp) | -c -nologo -MD -W3 -O2 -std:c++latest -Isrc /EHsc -DNDEBUG -Fobuild\.objs\clubmoss\windows\x64\release\src\cli\main.cpp.obj |
| Release link flags (clubmoss.exe) | -nologo -dynamicbase -nxcompat -machine:x64 -libpath:build\windows\x64\release /opt:ref /opt:icf -out:build\windows\x64\release\clubmoss.exe /implib:build\windows\x64\release\clubmoss.lib |
| Binary | `583680` bytes; SHA-256 `519e780a5cfe9e056b8841db81940d52f524808344d2424d12a681a1d76706be` |
| Probe binary | `577024` bytes; SHA-256 `a56b896d2ef09dfeeab6009f40dc04004cca911f8453cd717657d9c9687f240d` |
| OS | Microsoft Windows 11 专业版; version 10.0.26300; build 26300.10251; Windows-11-10.0.26300-SP0 |
| CPU | Intel(R) Core(TM) i7-10700K CPU @ 3.80GHz; physical cores 8, logical cores 16 (os.cpu_count()=16); max clock 3792 MHz |
| Physical memory | 31.87 GiB total; 15.40 GiB available at capture |
| Power | scheme `8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c` (电源方案 GUID: 8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c  (高性能)); AC online True (ACLineStatus=1, BatteryFlag=128) |
| Affinity | harness process `0xffff`, system `0xffff`; children ['65535'] |
| Parallel env | `OMP_NUM_THREADS=<unset>`, `OMP_THREAD_LIMIT=<unset>`, `OMP_DYNAMIC=<unset>`, `MKL_NUM_THREADS=<unset>`, `MKL_DYNAMIC=<unset>`, `OPENBLAS_NUM_THREADS=<unset>`, `BLIS_NUM_THREADS=<unset>`, `VECLIB_MAXIMUM_THREADS=<unset>`, `NUMEXPR_NUM_THREADS=<unset>`, `RAYON_NUM_THREADS=<unset>`, `XMAKE_JOBS=<unset>`, `NUMBER_OF_PROCESSORS=16` |
| Core threading | single-threaded by design; no parallel CLI option; harness uses one child at a time |

Representative verbatim release commands from the verbose build log:

```text
"C:\\Program Files (x86)\\Microsoft Visual Studio\\2022\\BuildTools\\VC\\Tools\\MSVC\\14.43.34808\\bin\\HostX64\\x64\\cl.exe" -c -nologo -MD -W3 -O2 -std:c++latest -Isrc /EHsc -DNDEBUG -Fobuild\.objs\clubmoss\windows\x64\release\src\cli\main.cpp.obj src\cli\main.cpp
"C:\\Program Files (x86)\\Microsoft Visual Studio\\2022\\BuildTools\\VC\\Tools\\MSVC\\14.43.34808\\bin\\HostX64\\x64\\link.exe" -nologo -dynamicbase -nxcompat -machine:x64 -libpath:build\windows\x64\release /opt:ref /opt:icf clubmoss_core.lib -out:build\windows\x64\release\clubmoss.exe build\.objs\clubmoss\windows\x64\release\src\cli\args\args.cpp.obj build\.objs\clubmoss\windows\x64\release\src\cli\io\decoders.cpp.obj build\.objs\clubmoss\windows\x64\release\src\cli\io\toml.cpp.obj build\.objs\clubmoss\windows\x64\release\src\cli\main.cpp.obj build\.objs\clubmoss\windows\x64\release\src\cli\report\report.cpp.obj build\.objs\clubmoss\windows\x64\release\src\cli\report\writer.cpp.obj /implib:build\windows\x64\release\clubmoss.lib
```

All product compile flag sets and the raw verbose configure/build/probe logs are retained under `build/`; the full metadata is in `environment.json`.

### Fixed inputs and effective parameters

| Role | Path (as passed to CLI) | Bytes | SHA-256 |
|---|---|---|---|
| config | `benchmarks\m0\config.toml` | 4857 | `d5f2685cad4f72fca7002be0b948389b07426bfa66cde85c0d1d235eaeccaaed` |
| features | `examples\real-bilingual\features.toml` | 70359 | `a7be8e942c08410ac6457ffdac4236793fcc26b1d7bf090c07b33c284b2ebd41` |

- Effective core config: `{"epoch_stagnation_limit": 1000, "max_epochs": 1000, "max_restarts": 0, "population_size": 16}`; full config snapshot is in `environment.json`. Benchmark config differs from the example config only in `max_epochs` (5→1000) and `epoch_stagnation_limit` (2→1000); no example default was changed.
- Effective search params (also in every report): `{"evaluation_budget": 4800, "evaluation_budget_source": "command-line", "flaw_penalty": 0.01, "flaw_penalty_source": "default", "seed": "0", "seed_source": "command-line", "time_limit_ms": 0, "time_limit_ms_source": "default", "top_k": 5, "top_k_source": "command-line"}`.
- Effective gram counts (raw entry counts, occurrences from the fixture tables; each table's `sum_of_counts` equals its `retained_occurrences`):

| Language | Table | Entries | total_occurrences | retained_occurrences | sum of entry counts |
|---|---|---|---|---|---|
| chinese | char_counts | 30 | 83637616 | 83637616 | 83637616 |
| chinese | pair_counts | 256 | 99321965 | 97078902 | 97078902 |
| chinese | bigram_counts | 256 | 67953166 | 66972914 | 66972914 |
| chinese | trigram_counts | 256 | 53914245 | 36027445 | 36027445 |
| english | char_counts | 30 | 14753867 | 14753867 | 14753867 |
| english | pair_counts | 256 | 18176757 | 17297859 | 17297859 |
| english | bigram_counts | 256 | 11330935 | 10868145 | 10868145 |
| english | trigram_counts | 256 | 8095724 | 4123329 | 4123329 |

### Fixture provenance, rights caveat, and cache state

- The fixture is the ticket-07 **real-derived** bilingual fixture in `examples/real-bilingual/`: its integer counts were mechanically mapped from two legacy corpus cache payloads (Chinese and English). Raw legacy books and cache payloads are not committed here or in the fixture. Provenance source hashes, the conversion rule, `top_n = 256` cutoff and count totals are documented in `examples/real-bilingual/README.md`.
- **Data rights are unresolved**: the derived counts are included for local research, validation and test use only, are not a production corpus and are **not cleared for redistribution**. This bundle does not resolve or claim a license for the underlying source data. This is a derived-count fixture, not a statement that the real-sample licensing decision is settled.
- **Cache state**: OS file/loader caches were **not flushed** and no privileged cache-drop was attempted. The cold block has no warmup and no prior same-case run, but build staging, the correctness tests (which invoke the release CLI on other configurations), and the staging copies themselves can warm OS caches; only the earliest cold samples could plausibly be cache-cold. Warm uses untimed warmups on the same inputs; OS caches are still not flushed. The core has no persistent search cache across processes.
- **Warmup handling**: CLI warmups and the probe warmup are in `warmups.jsonl` and are not counted in any primary or paired statistic. All warmups exited 0 and matched the same semantic digest.

## Reproduction

From the worktree root in PowerShell (local TEMP/TMP avoids host temp-ACL issues):

```powershell
$env:TEMP = Join-Path $PWD 'build\tmp'; $env:TMP = $env:TEMP
xmake f -c -m release -y
xmake build -v -y
xmake build -v -y m0_stage_probe
xmake run unit_tests_core
xmake run e2e_tests_cli
# then the harness, with the exact argv recorded in environment.json:
& 'C:\Users\sun\.dsh\dsh-runtimes\dsh-primary-runtime\dependencies\python\python.exe' benchmarks\m0\bench.py run --run-id 2026-12-20-m0-release-baseline --out benchmarks\m0\results\2026-12-20-m0-release-baseline --work-dir build\m0-work\2026-12-20-m0-release-baseline --configure-log build\evidence\configure-verbose.log --build-log build\evidence\build-verbose.log --probe-build-log build\evidence\probe-build-verbose.log --verification-dir build\verification
```

`m0_stage_probe` is `set_default(false)` and is not built by the ordinary default-target build; it exists only for supporting stage attribution. The harness never changes product defaults, options or report schema.

## Evidence files

- `samples.jsonl` — all 100 timed release samples in execution order, with IDs, scenario/side/copy/round/pair/order, QPC ticks and duration, peak memory, CPU times, affinity, report path/hash, report timings, summary/evaluations, semantic digest.
- `probe.jsonl` — all 7 timed probe rounds and their raw timings; `warmups.jsonl` — all 5 warmup records.
- `reports/` — one unmodified release TOML report per timed release sample (100 files, 1299305 bytes total); `probe-reports/` — 7 probe reports.
- `environment.json` — complete environment/build/input/protocol/git metadata; `summary.json` — all aggregated statistics and invariant values (no rounding); `build/` — configure/build/probe verbose logs and computed flags; `verification/` — pre-collection unit/e2e records when provided.
- Each raw timed report contains its own `[timings]`; `samples.jsonl` and `probe.jsonl` are the sample-level raw evidence, so no statistic here is the only retained copy of a run.

## Limitations

- No OS cache flush, no privileged ETW/hardware counters, no CPU-frequency pinning/core isolation, and no claim of a quiet bare-metal lab. Affinity was recorded, not changed; background load and turbo/frequency behavior may affect individual samples. Results are specific to this machine/build/artifact.
- Report `build_report` and report publication, input read/hash, TOML parse/decode and argument parsing are timed only by the separate benchmark-only probe; the release report does not contain them. The probe is a different executable and its timings are supporting attribution, not publishable primary wall times. The full publication call cannot be split further without changing product code.
- `cli_elapsed_ms` is self-reported and intentionally excludes its own publication tail (elapsed patch, final flush, close, atomic replace) and process startup/teardown; the parent external wall time is the authoritative whole-process metric. No absolute pass/fail time threshold is defined by this bundle.
- The harness process APIs are Windows-only; TOML parsing uses Python 3.12 `tomllib`. The fixture's data-rights status remains unresolved as described above.

## Decision, conditional candidates, and retention gates

- **Optimization decision: baseline-only; no optimization landed.** No product/core/CLI semantics, defaults, options, budgets, diagnostics or report depth were changed. No C1/S1/S2 (or other) optimization was implemented or claimed.
- **What is hot**: the measured search-core stage is clearly the dominant release stage (median 354.193 ms; median 80.13% of external wall in warm, 80.01% in cold). Calibration is the next visible core stage (warm median 8.62% of external wall); report build/publication and CLI read/parse are small supporting-attribution shares. The probe exposes no single internal search operation, so this M0 evidence alone does not justify selecting or landing any specific optimization. Any follow-up must be a separate task with its own measured sub-stage evidence, correctness equivalence and paired A/B/A/A retention record.
- **Retention rules for any future candidate (from the milestone spec; not thresholds set here)**: correct on all observable outputs first (both languages' raw costs, normalization, veto boundary both sides, totals/penalized loss, tie payloads, complete archive/Top-K order, evaluation counts per generation, stop reason, cancellation at the same checkpoints); main metric improvement ≥ 3%, above A/A natural noise, faster in ≥ 4/5 pairs, and no reproducible regression on important non-target cases. Near a threshold, add pairs and an interval; p95 requires ≥ 100 independent samples. Neutral, within-noise or incorrect results do not enter defaults; an accepted combination must be re-baselined and benefits are not assumed additive.

