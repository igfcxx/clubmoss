# Clubmoss

石松：面向全拼的键盘布局优化工具。The CLI runs the complete public core pipeline — validation,
calibration, QWERTY baseline evaluation, population search, and candidate ranking — and writes a
versioned TOML report that mirrors the `RunResult` returned by `clubmoss::run`.

## Current boundary

- `clubmoss_core` is a pure static library. It does not read files, parse TOML, or write to standard
  streams. The full-flow entry point is `run(RunRequest{features, config, params}, RunHooks)`, which
  returns `std::expected<RunResult, CoreError>`. Lower-level public entry points such as
  `build_problem`, calibration, evaluation, search, and ranking remain available to unit tests and
  future adapters.
- The CLI owns argument parsing, file reads, TOML decoding, UTF-8 path handling, SHA-256 file
  digests, the wall-clock hook for an optional time limit, diagnostics, exit codes, report
  serialization, and the atomic report writer. It invokes `run` exactly once and reports values from
  `RunResult`; it does not recalculate scores, vetoes, rankings, archive counts, or calibration.
- A successful run writes only the report: standard output and standard error stay empty. Invalid
  input, invalid search parameters, a rejected baseline, a calibration mismatch, an unwritable
  report destination, and unexpected exceptions all exit non-zero with a stable diagnostic category
  and no new success report.

## Requirements and build

- Windows 10+ for the checked-in end-to-end driver (it uses Win32 process APIs), a C++26 compiler,
  and Xmake. The atomic report writer also has a POSIX fallback, but the end-to-end suite currently
  exercises the Windows implementation only.
- The first configuration downloads doctest 2.4.12 from GitHub. `xmake.lua` pins the source hash
  and installs its single header directly, without a CMake or Ninja step.

From the repository root:

```powershell
xmake f -c -m debug -y
xmake build
xmake run unit_tests_core
xmake run e2e_tests_cli
xmake run clubmoss -- --help
xmake run clubmoss -- --config examples/minimal/config.toml --features examples/minimal/features.toml --report build/report.toml
xmake run clubmoss -- --config examples/real-bilingual/config.toml --features examples/real-bilingual/features.toml --report build/real-report.toml --budget 64 --top-k 3
```

Use `xmake f -c -m release -y` for a release build. Targets are:

| Target | Kind | Purpose |
|---|---|---|
| `clubmoss_core` | static library | Validated domain, calibration, evaluation, search, ranking, and `run` |
| `clubmoss` | executable | Argument parsing, TOML inputs, core run invocation, versioned report writer |
| `unit_tests_core` | doctest executable | Core module tests |
| `e2e_tests_cli` | doctest executable | Black-box CLI tests and report oracle checks |

## Command line

```text
clubmoss --config <path> --features <path> --report <path> [options]
```

| Option | Default | Meaning |
|---|---|---|
| `--config <path>` | required | Configuration TOML |
| `--features <path>` | required | Bilingual features TOML |
| `--report <path>` | required | Report TOML destination, written atomically after a successful run |
| `--seed <uint64>` | `0` | Search seed |
| `--budget <uint64>` | `4800` | Evaluation budget |
| `--top-k <uint64>` | `5` | Requested number of feasible layouts |
| `--flaw-penalty <real>` | `0.01` | Search veto penalty |
| `--time-limit-ms <uint64>` | unlimited | Optional wall-clock limit in milliseconds |
| `-h`, `--help` | | Print help and exit 0 |

Both `--option value` and `--option=value` are accepted. A standalone `--` is accepted and ignored
so `xmake run clubmoss -- ...` forwards the remaining options unchanged. The public search-option
defaults are visible in `--help`. Engine settings are **not** CLI options; they come only from
`[engine]` in the configuration file and have no defaults.

The same invocation is a failure when any required option is missing: in particular `--report` is
not optional. There is no separate validation-only command and no implicit report destination.

### Exit status and diagnostics

- **Exit 0**: the core run completed and the report was written. This includes a valid run with
  zero feasible candidates and a run with fewer than the requested K feasible candidates. Standard
  output and standard error are both empty.
- **Exit 1**: any failure. Standard output is empty and standard error contains one diagnostic of
  the form `error: <category>: <detail>`. The category token and the leading
  `error: <category>:` shape are stable; detail text is for humans and includes field paths,
  TOML positions, or operating-system error codes where available.

| Category | Source |
|---|---|
| `invalid-arguments` | Missing/unknown CLI option, missing option value, or missing required option |
| `invalid-search-params` | Malformed search option or a rejected public search value |
| `input-unreadable` | Config/features file cannot be opened or read |
| `toml-syntax` | Malformed or duplicate-key TOML, with file and line/column in the detail |
| `field-shape` | Missing/unknown field, wrong type, wrong array size, or unsupported `format_version` |
| `invalid-features` | Core feature validation failure |
| `invalid-config` | Core layout/metric/limits/weights/engine validation failure |
| `invalid-baseline` | A legal layout plan whose constraints reject QWERTY |
| `invalid-layout` | A core layout-domain failure reported with that core category |
| `calibration-mismatch` | Core calibration domain or range failure |
| `report-unwritable` | Report destination directory/file problem, temp-file write or flush failure, or atomic replace failure; the detail includes the path and OS error where available |
| `internal-error` | Unexpected internal failure, including an unexpected exception |

Core categories use their own stable tokens from `to_string(CoreErrorCategory)`; core detail codes
(for example `out_of_range`, `invalid_count`, `baseline_rejected`) are snake_case. A failure
never creates or truncates the destination report: the report is fully written to a unique temp
file in the destination directory, flushed, closed, and only then atomically replaces the
destination. A failed replace leaves an existing valid report byte-for-byte unchanged and removes
the temp file; input and argument failures do not create any report or temp file.

## TOML report (`format_version = 1`)

The report is TOML 1.0 with no comments. Top-level `format_version = 1` comes first, followed by
the sections below in exactly this order. Within each table, scalar fields are emitted in the
order listed. Inline tables (layout descriptors and veto entries) use the field order shown.
Repeated `[[calibration.slots]]` entries use indices 0–5 in canonical slot order; repeated
`[[candidates]]` entries use the order of `RunResult::ranked_candidates()`.

### `[inputs]`

| Field | Value |
|---|---|
| `config_path` | Config path exactly as supplied on the command line (UTF-8 on Windows) |
| `config_sha256` | SHA-256 of the raw config file bytes, 64 lowercase hex digits |
| `features_path` | Features path exactly as supplied on the command line |
| `features_sha256` | SHA-256 of the raw features file bytes, 64 lowercase hex digits |

The digests are input identities, not the calibration domain identity. Two TOML files with the
same decoded content but different bytes have different input digests and reports differ in these
identity fields; the rest of the report is identical apart from timings.

### `[search]`

| Field (in order) | Value |
|---|---|
| `seed`, `seed_source` | Effective seed and where it came from |
| `evaluation_budget`, `evaluation_budget_source` | Effective main-search evaluation budget and its source |
| `top_k`, `top_k_source` | Effective requested K and its source |
| `flaw_penalty`, `flaw_penalty_source` | Effective flaw penalty and its source |
| `time_limit_ms`, `time_limit_ms_source` | Effective limit in milliseconds, or `0` for unlimited, and its source |

Each source is `"default"` when the option was omitted or `"command-line"` when the option was
present on the command line, even if the supplied value equals the default. `time_limit_ms = 0`
means unlimited because a supplied time limit must be positive. `seed` is **always** a TOML
decimal string, for example `seed = "0"`, `seed = "42"`, or
`seed = "18446744073709551615"`. This keeps the schema type stable across the whole `uint64`
range without overflowing TOML's signed 64-bit integers. The `[calibration].seed` policy constant
is a separate always-integer field.

A supplied `--time-limit-ms` is wired to `RunHooks::monotonic_clock_ms` using a steady clock in
milliseconds. The CLI does not supply progress or cancellation hooks.

### `[summary]`

| Field (in order) | Value |
|---|---|
| `stop_reason` | One of `budget_exhausted`, `epoch_stagnation`, `restart_stagnation`, `search_space_exhausted`, `time_limit_exceeded`, `cancelled` |
| `requested_k` | Effective requested K from `[search].top_k` |
| `feasible_count` | Actual number of returned feasible candidates |
| `epochs` | Completed search epochs from `SearchSummary` |
| `restarts` | Search restarts from `SearchSummary` |
| `archive_inserted_count` | Archive insertions |
| `archive_duplicate_count` | Archive duplicates |
| `archive_evicted_count` | Archive evictions |
| `archive_truncated` | Archive truncation flag, `true` or `false` |
| `best_loss` | Present only when `SearchSummary::best_loss` has a value; omitted otherwise |

`feasible_count` is the length of the actual ranked candidate list. It is never padded to
`requested_k`: fewer than K feasible layouts reports only those found, and zero feasible layouts
reports `feasible_count = 0`. When zero feasible candidates are returned there is no `candidates`
key and no `[[candidates]]` section.

### `[evaluations]`

| Field | Value |
|---|---|
| `calibration` | Actual calibration evaluations from `RunStats`; equals `[calibration].evaluations_used` |
| `search` | Actual main-search evaluations from `RunStats` |

Main-search evaluations and archive accounting are related by
`archive_inserted_count + archive_duplicate_count == search`.

### `[timings]`

| Field (in order) | Value |
|---|---|
| `validation_problem_ms` | `RunStats` validation/problem-construction duration |
| `calibration_ms` | `RunStats` calibration duration |
| `baseline_ms` | `RunStats` baseline evaluation duration |
| `search_ms` | `RunStats` search-core duration |
| `ranking_finalization_ms` | `RunStats` ranking/finalization duration |
| `total_ms` | `RunStats` whole-run duration |
| `cli_elapsed_ms` | CLI elapsed from process entry through complete report body temp write and first flush; excludes the publication tail described below |

All are non-negative milliseconds as TOML floats. The first six values are copied from
`RunResult::stats()` and are observation-only.

`cli_elapsed_ms` starts at process entry, at the top of `wmain` on Windows or `main` elsewhere,
before wide-to-UTF-8 argv conversion and argument parsing. It is sampled once the complete report
body has been serialized, written to the temp file, and flushed for the first time. The included
stages are therefore: process entry; wide argv to UTF-8 conversion (Windows); argument parsing;
search-parameter validation; config and features reads; SHA-256 computation; TOML parse/decode;
the single core `run` (validation/problem construction, calibration, QWERTY baseline, search, and
ranking/finalization); report serialization; and temp-file creation, complete body write, and first
flush. Excluded because they occur after the sample are: formatting and patching the fixed-width
elapsed field itself, the final flush, closing the temp file, the atomic replace/rename (including
write-through), and process teardown.

**Lead-approved acceptance clarification (2026-12-20, self-measurement circularity):** this
embedded report field is not claimed to include any of that publication tail. An embedded elapsed
value cannot observe the final write of its own value without leaving another tail unmeasured, so
ticket 08's external process wall clock is the authoritative full end-to-end measurement. The
acceptance boundary above is the agreed definition of `cli_elapsed_ms`. The field is reserved as a
fixed-width, right-aligned 32-byte TOML float (three decimal places; scientific notation only as
an extreme duration fallback) and patched in the temp file at the recorded byte offset before the
atomic replace.

Timing values are expected to differ between runs. They are excluded from the reproducibility
comparison below.

### `[config.layout]`

- `fixed_keys`: array of inline tables `{ pos = <int>, val = "<key>" }`, in the normalized order
  of `RunResult::config().layout().fixed_keys()` (ascending position).
- `mutable_zones`: array of inline tables `{ positions = [<int>, ...], values = ["<key>", ...] }`,
  in the normalized order of `RunResult::config().layout().zones()` (zones by minimum position;
  positions ascending; values ASCII ascending).

Positions are 0–29 in key-position order; values are one-character strings.

### `[config.metric]`

| Field | Shape and meaning |
|---|---|
| `key_costs` | 30 finite non-negative reals |
| `coordinates` | 30 `[x, y]` finite-real pairs |
| `fingers` | 30 integers 0–9: `left_pinky`=0, `left_ring`=1, `left_middle`=2, `left_index`=3, `left_thumb`=4, `right_thumb`=5, `right_index`=6, `right_middle`=7, `right_ring`=8, `right_pinky`=9 |
| `finger_bases` | 10 `[x, y]` finite-real pairs, finger order 0–9 |
| `pain_levels` | 30 rows of 30 integers in 0–4 |
| `pain_costs` | 5 finite non-negative reals |

These are the effective normalized metric parameters from `RunResult::config().metric()`.

### `[config.limits]`

In order: `finger_use_limits` (10 reals), `finger_mov_limits` (10 reals),
`hand_use_imbalance_limit` (real), `hand_mov_imbalance_limit` (real),
`allowed_pain_level` (integer 0–4), and `top_k_ngrams` (integer ≥ 1).

### `[config.weights.chinese]` and `[config.weights.english]`

Each has `key_cost`, `dis_cost`, and `seq_cost`, in that order, from the effective config.
Chinese precedes English.

### `[config.engine]`

In order: `population_size`, `max_epochs`, `epoch_stagnation_limit`, `max_restarts`. All four are
required inputs in the configuration file and have no hidden defaults.

### `[calibration]`

In order: `algorithm_version`, `numeric_policy_version`, `seed`, `evaluation_budget`,
`evaluations_used`, `domain_id`, followed by six `[[calibration.slots]]` tables. The policy fields
come from the public calibration constants: algorithm version `1`, numeric policy version `1`,
seed `4849344642024428371` (`0x434C55424D4F5353`, ASCII `"CLUBMOSS"`), and evaluation budget
`1024`. `domain_id` is 64 lowercase hex digits. `evaluations_used` is the actual total across all
six slots and equals `[evaluations].calibration`.

Each `[[calibration.slots]]` entry is emitted in canonical order — Chinese `key_cost`,
`dis_cost`, `seq_cost`, then English `key_cost`, `dis_cost`, `seq_cost` — with fields in this
order: `index` (0–5), `language` (`chinese` or `english`), `metric` (`key_cost`, `dis_cost`, or
`seq_cost`), `basis` (`analytic`, `searched`, or `constant`), `min`, `max`, and
`evaluations_used`.

`evaluation_budget` in this section is the calibration policy's budget for each searched slot, not
a cap on the total across slots. Analytic key-cost slots and constant ranges use zero evaluations;
searched non-key slots use up to that per-slot budget, or enumerate a small layout space exactly.
In the minimal example the four searched slots each use 1024 evaluations, so
`evaluations_used` and `[evaluations].calibration` are 4096. `min` and `max` are the frozen bounds
for the slot and `evaluations_used` there is that slot's actual count; the six slot counts sum to
`[calibration].evaluations_used`.

### `[baseline]` and `[[candidates]]`

`[baseline]` is the QWERTY evaluation. Its fields, in order, are:

| Field | Meaning |
|---|---|
| `layout` | 30 one-character strings in key-position order 0–29 (`layout[pos]` is the key at that position) |
| `feasible` | Whether the layout has zero veto violations |
| `total_score` | Total weighted score from `Evaluation` |
| `violation_count` | Sum of the Chinese and English violation counts |
| `rank` | Present only when the baseline is feasible; the joint rank assigned with candidates. Infeasible baselines have no rank key |

After those fields come `[baseline.chinese]` and `[baseline.english]`, in that order. Each
language block contains, in order:

| Field | Shape and meaning |
|---|---|
| `raw_costs` | Three raw costs in metric order: `key_cost`, `dis_cost`, `seq_cost` |
| `normalized` | Three Min-Max normalized values clamped to `[0, 1]` |
| `unclamped` | Three pre-clamp normalized values |
| `clamp_counts` | Three integers, each `0` or `1`: whether that metric was clamped |
| `contributions` | Three weighted contributions (`weight * normalized`) |
| `violation_count` | Number of triggered vetoes for this language; equals `vetoes` length |
| `vetoes` | Array of inline veto tables, in `Evaluation` order; `[]` when none triggered |

A veto inline table always begins `rule`, `actual`, `threshold`. `rule` is one of:

| Rule token | Extra field |
|---|---|
| `finger_usage` | `finger = "<finger token>"` |
| `hand_usage_imbalance` | none |
| `finger_movement_share` | `finger = "<finger token>"` |
| `hand_movement_imbalance` | none |
| `ngram_pain` | `keys = ["<key>", ...]` with two or three keys |

Finger tokens are `left_pinky`, `left_ring`, `left_middle`, `left_index`, `left_thumb`,
`right_thumb`, `right_index`, `right_middle`, `right_ring`, `right_pinky`. `actual` and `threshold`
are finite reals from the core's veto report; thresholds are exclusive and compared strictly with
`actual > threshold`, so equality passes and no numeric tolerance applies. The baseline's
`violation_count == 0` iff both language counts are zero, and `feasible == (violation_count == 0)`.
`total_score` is the sum of the six contributions.

Zero or more `[[candidates]]` tables follow the baseline, in the order returned by
`RunResult::ranked_candidates()` (which is rank order). Each candidate has exactly the same field
arrangement as `[baseline]` — `layout`, `feasible`, `total_score`, `violation_count`, `rank`, then
`[candidates.chinese]` and `[candidates.english]` with the language fields above — except that
`rank` is always present. Candidates are feasible, unique by layout, and their count equals
`[summary].feasible_count`. The feasible baseline may appear in ranking with them through its
`rank`, but it is never appended to the candidate list.

### Number formatting and reproducibility

- Floating-point fields are formatted with `std::to_chars` in general format at
  `std::numeric_limits<double>::max_digits10` (17 significant digits), appending `.0` when the
  token has no `.` or exponent. Negative zero is canonicalized to `0.0`. This round-trips every
  finite double. Non-finite tokens, if a core observation ever produced one, use TOML's `nan`,
  `inf`, or `-inf` spelling.
- Strings are TOML basic strings with standard escapes for quote, backslash, and control bytes;
  printable UTF-8 is emitted directly. Integers are decimal. Arrays and inline tables use a fixed
  deterministic layout and trailing-comma-free scalar arrays; inline tables stay on one line.
  There are no comments.
- For the same input bytes, configuration, search options, and seed, repeated runs produce the
  same report text except for the `[timings]` fields (`cli_elapsed_ms` normally differs, and stage
  durations are observations). Candidate order, scores, calibration values, counts, and stop reason
  are identical. Tests compare full report text with timing lines removed. Input path/digest fields
  also differ when the raw file identity differs; canonical-equivalent feature TOML files produce
  identical reports after removing `[timings]` and the two feature identity lines.
- A supplied time limit can make stopping depend on machine timing; that is the purpose of the
  option. Reproducibility claims apply to runs with the same stopping outcome.
- Value-dependent shapes are limited to documented optional-field absence; there are no
  value-dependent TOML types. `[summary].best_loss` is a float when present and omitted when the
  core reports no best loss; `[baseline].rank` is an integer when the baseline is feasible and
  omitted when it is infeasible; and the top-level `candidates` array along with every
  `[[candidates]]` table is omitted when there are zero feasible candidates. All other fields are
  always present with one fixed TOML type.

## Feature file

Both files start with the top-level integer `format_version = 1`. A complete valid pair of files is
in [`examples/minimal`](examples/minimal); its values are illustrative, not a production tuning.
A second, real-derived bilingual count fixture lives in
[`examples/real-bilingual`](examples/real-bilingual); its
[provenance README](examples/real-bilingual/README.md) records exact source paths and SHA-256
hashes, the legacy-to-new conversion rule, `top_n = 256`, count totals, and the unresolved
data-rights status.

```toml
format_version = 1

[chinese.char_counts]
total_occurrences = 5
retained_occurrences = 5
entries = [
    { key = "N", count = 1 },
    # ... all 30 keys, including zero-count keys
]

[chinese.pair_counts]       # pair with one optional space symbol
total_occurrences = 5
retained_occurrences = 5
entries = [{ keys = ["N", "I"], count = 1 }]

[chinese.bigram_counts]     # keys only
total_occurrences = 3
retained_occurrences = 3
entries = [{ keys = ["N", "I"], count = 1 }]

[chinese.trigram_counts]    # keys only
total_occurrences = 1
retained_occurrences = 1
entries = [{ keys = ["H", "A", "O"], count = 1 }]
```

`[english]` has the same four tables. Entries may also be written as
`[[chinese.char_counts.entries]]` tables. Required fields are:

- every table: `total_occurrences`, `retained_occurrences`, `entries`;
- character entries: exactly `key`, `count`;
- gram entries: exactly `keys`, `count`.

Character entries are single strings and must cover all 30 keys: `A`-`Z`, `,`, `.`, `/`, `;`.
Gram `keys` are string arrays; length is checked by the core. ASCII lowercase folds to uppercase.
A space is accepted only as a symbol in the space-separated pair table (`pair_counts`). Character
counts may be zero; gram counts must be positive. Duplicate sequences after folding are rejected.
The maximum entry counts are pair 320, bigram 320, and trigram 640. Empty tables are rejected.

For each table, `retained_occurrences` must equal the sum of retained counts; `total_occurrences`
must be at least `retained_occurrences` and positive. For character tables both totals must equal
the sum of all character counts. Frequencies and retention ratios are derived only from the integer
counts and totals by the core; the file has no frequency fields. Entry order is canonicalized by
count descending and then ASCII sequence ascending. The core does not truncate input.
The language label is part of each validated profile: only `Language::Chinese` and
`Language::English` are accepted, and invalid labels fail with `invalid-features` / `out_of_range`.
`BilingualCorpus::from_profiles` requires the Chinese slot to hold the Chinese profile and the
English slot to hold the English profile; swapped or duplicated slots fail with
`invalid-features` / `language_slot_mismatch`.

## Configuration file

The top-level shape is fixed and every listed numeric field is required:

```toml
format_version = 1

[layout]
fixed_keys = [{ pos = 19, val = ";" }]          # pos and val
mutable_zones = [
    { positions = [20, 21, 22, 23], values = ["Z", "X", "C", "V"] },
]

[metric]
key_costs = [30 reals]                          # finite, >= 0
coordinates = [[x, y], ...]                     # exactly 30 pairs, finite
fingers = [30 integers]                         # each in 0..9
finger_bases = [[x, y], ...]                    # exactly 10 pairs, finite
pain_levels = [[30 integers] x 30]              # each in 0..4
pain_costs = [5 reals]                          # finite, >= 0

[limits]
finger_use_limits = [10 reals]
finger_mov_limits = [10 reals]
hand_use_imbalance_limit = 0.0
hand_mov_imbalance_limit = 0.0
allowed_pain_level = 0                          # 0..4
top_k_ngrams = 1                                # >= 1

[weights.chinese]
key_cost = 1.0
dis_cost = 1.0
seq_cost = 1.0

[weights.english]
key_cost = 1.0
dis_cost = 1.0
seq_cost = 1.0

[engine]
population_size = 16                            # >= 1
max_epochs = 5                                  # >= 0
epoch_stagnation_limit = 2                      # >= 1
max_restarts = 0                                # >= 0
```

All real fields accept a TOML float or integer literal; integer fields require an integer literal.
Every array above has the exact shown shape (30, 30x2, 30, 10x2, 30x30, 5, 10, or 10 elements).
Missing, unknown, and wrongly typed fields or wrongly sized arrays are `field-shape`; semantically
invalid values reach the core and become `invalid-config`.

Validation rules for the five sections:

- **Layout**: the fixed keys and mutable zones must form a complete partition of all 30 positions
  and all 30 key values, with each mutable zone containing at least two keys. Empty and singleton
  zones, positions/values length mismatch, invalid positions/values, duplicate positions/values,
  and incomplete coverage are rejected. Empty zones are reported across every zone first, then
  singleton zones, then length mismatches; duplicate positions and then duplicate values are also
  checked globally across fixed keys and zones before coverage. Invalid positions/values are
  reported after the three shape rules and before duplicate checks. Within one rule, the first
  error in fixed-key or zone input order is reported. Fixed keys are normalized by
  position, zones by minimum position, positions ascending, and values ASCII ascending. Inside a
  zone, only the set of values is significant, so any arrangement in a legal zone is accepted.
  QWERTY uses the same legality check; a legal configured space that rejects QWERTY fails as
  `invalid-baseline` with code `baseline_rejected`.
- **Metric**: `key_costs` and `pain_costs` are finite and non-negative; coordinates and finger
  bases are finite; `fingers` is an integer per position in `0..9`; pain levels are integers in
  `0..4`. Derived distance, base-travel, finger/left-hand and pain tables are built once in
  `MetricTables`.
- **Limits**: all four numerical limits are finite and non-negative (the `100.0` thumb sentinel is
  allowed); `allowed_pain_level` is in `0..4`; `top_k_ngrams` is at least 1.
- **Weights**: each of the six values is finite and non-negative. Zero, including all-zero, is
  legal. Values are not normalized; a zero-weight item still retains its raw and normalized values.
- **Engine**: `population_size >= 1`, `max_epochs >= 0`, `epoch_stagnation_limit >= 1`, and
  `max_restarts >= 0`. It is independent of the CLI budget; there is no product-derived budget and
  no legacy default.

Search options are validated by `validate_search_params`, the same core function used by search
entry points: evaluation budget and top-k must be positive, flaw penalty finite and non-negative,
and a supplied time limit positive. The seed accepts any `uint64`.

### TOML decoding

The CLI's decoder supports the constructs needed by this schema: `[table]` and
`[[array.of.tables]]`, dotted keys, inline tables, arrays with multiline formatting and trailing
commas, basic/literal strings (including multiline strings and standard escapes), integer literal
bases with underscores, floats (`inf`/`nan` accepted syntactically and rejected by the core where
a finite value is required), booleans, and comments. Duplicate keys and duplicate table definitions
are `toml-syntax`. TOML date/time values are not part of the input schema. Multiline inline tables
with trailing commas are accepted as an input-format convenience.

## Core API and identities

The primary full-flow API is:

```cpp
clubmoss::RunRequest request{
    .features = features, // decoded BilingualFeatures
    .config = config,     // decoded ConfigDraft
    .params = clubmoss::SearchParams{}, // public defaults
};
auto result = clubmoss::run(request, clubmoss::RunHooks{});
// std::expected<RunResult, CoreError>
```

`run` validates and normalizes the problem, calibrates, evaluates the QWERTY baseline, performs
the population search, and ranks the feasible candidate subset. It returns only a complete
`RunResult`; failures propagate as `CoreError` with no partial result. `RunResult` exposes
read-only `config()`, `params()`, `calibration()`, `baseline()`, `ranked_candidates()`, `search()`,
and `stats()`. The CLI constructs its report solely from these accessors plus the raw input paths,
raw-byte digests, option presence, and its own elapsed observation. `RunHooks` can carry an
injected monotonic clock (used by the CLI only when a time limit is supplied), a progress callback,
and a cancellation predicate; the CLI supplies only the clock.

The lower-level public entry point for validation-only use remains:

```cpp
auto problem = clubmoss::build_problem(features, config_draft);
// std::expected<Problem, CoreError>
```

`build_problem` validates the Chinese and English profiles, then the configuration (layout first),
then the QWERTY baseline. On success `Problem` owns the normalized `Config`, `BilingualCorpus`,
derived `MetricTables`, and `CalibrationDomainId`. On failure it returns only a structured
`CoreError`; no partially valid object is exposed. Rebuilding from equal inputs yields equal values,
and input entry order does not change canonical content.

Validated values are immutable value types: their data is private and reachable only through
`const` accessors. Construction is restricted to validated factories: `Layout::from_values`,
`LayoutPlan::build`, `CorpusProfile::build`, `MetricParameters::build`, `VetoLimits::build`,
`MetricWeights::build`, `EngineConfig::build`, `Config::build` (also exposed as `build_config`),
`BilingualCorpus::from_profiles`, `MetricTables::from_metric`, and `Problem::build` (also exposed
as `build_problem`). In particular, `Config`, its nested values, `BilingualCorpus`, `MetricTables`,
and `Problem` cannot be aggregate-initialized, default-constructed, or mutated through public
fields. Read them with accessors:

```cpp
const clubmoss::Problem& problem = *result;
const auto& metric = problem.config().metric();
const double first_key_cost = metric.key_costs()[0];
const auto domain_hex = problem.calibration_domain_id().to_hex();
```

The calibration policy is defined in `src/core/calibration.hpp` and is provisional to this
milestone's encoding version:

| Constant | Value |
|---|---|
| `CALIBRATION_ALGORITHM_VERSION` | `1` |
| `NUMERIC_POLICY_VERSION` | `1` |
| `CALIBRATION_SEED` | `0x434C55424D4F5353` (`"CLUBMOSS"`) |
| `CALIBRATION_EVALUATION_BUDGET` | `1024` per searched slot |

`CALIBRATION_POLICY` bundles these values and is the default policy argument of
`compute_calibration_domain_id`. The domain-ID encoding is a versioned canonical tagged
little-endian SHA-256 of the normalized layout plan, both corpus profiles (keys, counts, totals),
the metric parameters, and the calibration policy. Floating-point fields are hashed by their
IEEE-754 bits after canonicalizing `-0.0` to `+0.0`. Metric weights, veto limits, engine settings,
and CLI search parameters are deliberately excluded. Changing policy constants or the encoding
requires a version update.

## Tests and scope

Unit tests cover layout validation ordering, feature, config, metric-table, search-parameter,
problem construction, validated-model immutability, calibration, evaluation, search, ranking, run
composition, domain-ID sensitivity, and SHA-256 behavior.

End-to-end tests invoke the built `clubmoss` executable as a black box and cover: help and option
defaults; every required option; unreadable input; TOML syntax and field shape; invalid search
parameters, features, configuration, and baseline rejection; report destination failures including
an atomic replace blocked by a locked existing report (the old report must remain byte-for-byte
unchanged and no temp file may remain); complete report sections, stable order, and every
prescribed field for the minimal bilingual example; effective search options and `default` versus
`command-line` sources; a feasible QWERTY baseline with joint rank and ranked candidates; a valid
run with zero feasible candidates; an enumerable space with fewer than K feasible layouts and only
the actual candidates reported, with `search_space_exhausted`; a run with a supplied time limit;
full-report reproducibility apart from timing fields; canonical-equivalent feature TOML input
forms; UTF-8/Unicode input and report paths; the always-string seed representation across the
`uint64` range; and a test-only in-process oracle that runs `clubmoss::run` on the same inputs and
compares the report field by field with the public `RunResult` (excluding only stage durations
measured in the separate CLI process).

The real-derived fixture in `examples/real-bilingual` is also exercised by the black-box CLI
suite. With its deterministic relaxed-limit configuration and `--seed 0 --budget 64 --top-k 3`,
the test reads the generated report and checks input digests, stable section order, effective
search values and sources, the exact summary/counts, six-slot calibration, a feasible QWERTY
baseline at rank 4 with finite real-count raw costs, three feasible ranked candidates with the
expected total scores, and field-for-field equality with an in-process `clubmoss::run` of the same
fixture. The fixture provenance, including source hashes and the unresolved rights status, is in
[`examples/real-bilingual/README.md`](examples/real-bilingual/README.md).

`examples/minimal` is a small synthetic bilingual fixture ("NI HAO"/"HELLO") used as a stable
smoke-and-contract example, not a production tuning. `examples/real-bilingual` is derived from
local legacy cache payloads for real-count acceptance coverage; its data rights remain unresolved
and it is for local research/validation use only (see its provenance README). Performance evidence
remains follow-up ticket 08 scope and can reuse this fixture. The CLI has no cancellation or
progress option, so the `cancelled` stop-reason token is part of the stable mapping but is not
reachable through this CLI. A black-box trigger for the `internal-error` catch-all is intentionally
not part of the test suite; unexpected exceptions and report-document invariant failures use that
category.
