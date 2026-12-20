# Clubmoss

石松：面向全拼的键盘布局优化工具。This branch implements ticket 01, the validated input boundary:
a pure in-memory C++ core turns two decoded TOML inputs into a normalized `Problem`, and a small CLI
reads the files, classifies failures, and prints their content identities.

## Current boundary

- `clubmoss_core` is a pure static library. It does not read files, parse TOML, or write to standard
  streams. Public entry points are `LayoutPlan::build`, `CorpusProfile::build`, `build_config`,
  `validate_search_params`, and `build_problem`.
- The CLI owns argument parsing, file reads, TOML decoding, SHA-256 file digests, diagnostics, and
  exit codes. It does not reimplement layout, corpus, veto, or scoring rules.
- Validation stops after a `Problem` is built. This milestone does not calibrate, evaluate, search,
  or write a report. `--report` is accepted so the final invocation shape is stable, but the path
  is not created or touched. Later tickets add calibration and the run/report path.

## Requirements and build

- Windows 10+ (the end-to-end test driver uses Win32 process APIs), a C++26 compiler, and Xmake.
- The first configuration downloads doctest 2.4.12 from GitHub. `xmake.lua` pins the source hash
  and installs its single header directly, without a CMake or Ninja step.

From the repository root:

```powershell
xmake f -c -m debug -y
xmake build
xmake run unit_tests_core
xmake run e2e_tests_cli
xmake run clubmoss -- --help
xmake run clubmoss -- --config examples/minimal/config.toml --features examples/minimal/features.toml
```

Use `xmake f -c -m release -y` for a release build. Targets are:

| Target | Kind | Purpose |
|---|---|---|
| `clubmoss_core` | static library | Validated domain values, canonical domain identity |
| `clubmoss` | executable | TOML input, CLI options, validation summary |
| `unit_tests_core` | doctest executable | Core module tests |
| `e2e_tests_cli` | doctest executable | Black-box CLI tests |

## Command line

```text
clubmoss --config <path> --features <path> [options]
```

| Option | Default | Meaning |
|---|---|---|
| `--config <path>` | required | Configuration TOML |
| `--features <path>` | required | Bilingual features TOML |
| `--report <path>` | none | Reserved report path; accepted but not written in ticket 01 |
| `--seed <uint64>` | `0` | Search seed |
| `--budget <uint64>` | `4800` | Evaluation budget |
| `--top-k <uint64>` | `5` | Requested number of feasible layouts |
| `--flaw-penalty <real>` | `0.01` | Search veto penalty |
| `--time-limit-ms <uint64>` | unlimited | Optional wall-clock limit |
| `-h`, `--help` | | Print help and exit 0 |

Both `--option value` and `--option=value` are accepted. A standalone `--` is accepted and ignored
so `xmake run clubmoss -- ...` forwards the remaining options unchanged. The public search-option
defaults are visible in `--help`. Engine settings are **not** CLI options; they come only from
`[engine]` in the configuration file and have no defaults.

On a valid input the CLI prints:

```text
validation: ok
config_sha256: <64 lowercase hex digits>
features_sha256: <64 lowercase hex digits>
calibration_domain_id: <64 lowercase hex digits>
```

The two `*_sha256` values are SHA-256 digests of the raw file bytes. They are input identities, not
the canonical calibration domain identity. Nothing else is printed to standard output.

Failures exit with code 1 and print one diagnostic to standard error of the form
`error: <category>: <detail>`. The category token and the leading `error: <category>:` shape are
stable CLI outputs; detail text is for humans. Categories are:

| Category | Source |
|---|---|
| `invalid-arguments` | Missing/unknown CLI option or missing option value |
| `input-unreadable` | Config/features file cannot be opened or read |
| `toml-syntax` | Malformed or duplicate-key TOML |
| `field-shape` | Missing/unknown field, wrong type or wrong array size or `format_version` |
| `invalid-search-params` | Malformed search option or a rejected public search value |
| `invalid-features` | Core feature validation failure |
| `invalid-config` | Core layout/metric/limits/weights/engine validation failure |
| `invalid-baseline` | A legal layout, but the configured constraints reject QWERTY |
| `internal-error` | Unexpected internal failure |

Core categories use their own stable tokens from `to_string(CoreErrorCategory)`; core detail codes
(for example `out_of_range`, `invalid_count`, `baseline_rejected`) are snake_case. Structured
`CoreError` values contain context and codes only, never user-facing prose. Failure never writes a
success report; at this milestone no code path writes a report at all.

## Feature file

Both files start with the top-level integer `format_version = 1`. A complete valid pair of files is
in [`examples/minimal`](examples/minimal); its values are illustrative, not a production tuning.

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

`[english]` has the same four tables. Entries may also be written as `[[chinese.char_counts.entries]]`
tables. Required fields are:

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
fields. `BilingualCorpus::from_profiles` returns `std::expected<BilingualCorpus, CoreError>` and
rejects profiles whose language labels do not match their Chinese and English slots. Read them with
accessors:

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
| `CALIBRATION_EVALUATION_BUDGET` | `1024` |

`CALIBRATION_POLICY` bundles these values and is the default policy argument of
`compute_calibration_domain_id`. A later calibration implementation must use the same policy and
constants rather than private copies. The domain-ID encoding is a versioned canonical tagged
little-endian SHA-256 of the normalized layout plan, both corpus profiles (keys, counts, totals),
the metric parameters, and the calibration policy. Floating-point fields are hashed by their
IEEE-754 bits after canonicalizing `-0.0` to `+0.0`. Metric weights, veto limits, engine settings,
and CLI search parameters are deliberately excluded. Changing policy constants or the encoding
requires a version update.

## Tests and limits of this ticket

Unit tests cover layout validation ordering, feature, config, metric-table, search-parameter,
problem construction, validated-model immutability, domain-ID sensitivity, and SHA-256 behavior.
End-to-end tests invoke the built executable and
cover help/defaults, valid identity output, unreadable input, TOML syntax, field shape, search
parameter errors, feature/config errors, baseline rejection, and the absence of report writes.

Not implemented in this ticket: frequency-based scoring, calibration range search, the population
search, stopping/time-limit behavior, TOML report generation, and writing any report. Those belong
to later delivery tickets and must build on the validated `Problem` and the policy above.
