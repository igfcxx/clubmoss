# Real-derived bilingual fixture

This directory contains a fixed, new-schema bilingual feature fixture derived from two local
legacy corpus cache payloads, plus a deterministic configuration used by the CLI black-box tests.
The fixture contains derived integer counts only. Raw cache files and book payloads are not
committed here.

## Provenance and source hashes

The source files are in the local `legacy-reference` cache at repository root (they are not part
of this fixture commit):

| Language | Source file (relative to repository root) | Bytes | SHA-256 |
|---|---|---:|---|
| Chinese | `legacy-reference/cache/corpus/e05b19d4a8f7fafeaa11c2a9a745ab0ebe19e32d0281384b6152cd71b41c7459/manifest.toml` | 140 | `50833697f6989bf5e206eb9aa12bc0cca479dab39fe15660211f6fc6702f5390` |
| Chinese | `legacy-reference/cache/corpus/e05b19d4a8f7fafeaa11c2a9a745ab0ebe19e32d0281384b6152cd71b41c7459/payload.toml` | 39,697 | `2c2329797ae975173896c320da963391373b9297ecc2f79a3d189e8f0e8da404` |
| English | `legacy-reference/cache/corpus/56ca8ee223da107e9b08611e1d2066eda62ee7413f83cbf1020e3c171377430c/manifest.toml` | 140 | `294e633b998ba2575d09a254644bd1b176dbac400e8842a7cc53800eacc871ed` |
| English | `legacy-reference/cache/corpus/56ca8ee223da107e9b08611e1d2066eda62ee7413f83cbf1020e3c171377430c/payload.toml` | 39,168 | `f704d8a5f8fe570a081567697482779b1da072dc7732fbf905a226aef8bb55c2` |

The Chinese manifest records `schema_version = 1`, `artifact_digest =
b1b83caade4fb9c4c2e3feeb6f0c8f806ea5f6967aea44afc9b81bd0194b1274`, created at
`2026-10-20T07:30:32Z`. Its payload records `language = "Chinese"`, `top_n = 256`,
`normalization_policy = 1`, `source_digest =
78effe79f6a7cf369252b3ab7e826992fe69a614091d4794b598528b4590f9fb`, and `resource_digest =
094e1a826f3476adda7e666145a9eaaa1054147a7e400eb5fcd75376335fb148`.

The English manifest records `schema_version = 1`, `artifact_digest =
46fec37843be8e590b84a5ac82ea4d46020a37eae7c57b88f032241b5ac0b0c1`, created at
`2026-10-20T07:30:34Z`. Its payload records `language = "English"`, `top_n = 256`,
`normalization_policy = 1`, `source_digest =
00ce1bd49a2e82c399243f17725ee6b78d281d9993335e0cbb3b365814b1efff`, and `resource_digest =
0000000000000000000000000000000000000000000000000000000000000000`.

Derived files:

| File | Bytes | SHA-256 |
|---|---:|---|
| `features.toml` | 70,359 | `a7be8e942c08410ac6457ffdac4236793fcc26b1d7bf090c07b33c284b2ebd41` |
| `config.toml` | 4,851 | `b08cc640e71fc59912d30533c10651661a7246c6e52f0f019c30e1953775bb5f` |

## Conversion rule

The conversion was a deterministic mechanical mapping of counts; no corpus text was read,
tokenized, or regenerated.

1. `format_version = 1` was added at the top. Both languages have the four new-schema tables
   `char_counts`, `pair_counts`, `bigram_counts`, and `trigram_counts`.
2. The legacy `char_counts` array has 30 entries in legacy `KEY_SET` order:
   `A`–`Z`, `,`, `.`, `/`, `;` (see `legacy-reference/src/core/common/keys.hpp`,
   `detail::KEY_VALS`). Each index was mapped to its character. Entries were written as
   `{ key = "<character>", count = <unchanged integer> }` in the new schema's canonical
   ASCII-ascending key order: `,`, `.`, `/`, `;`, then `A`–`Z`. That is the order used by
   `examples/minimal/features.toml`.
3. Legacy `[[pair_count]]` entries have ASCII code fields `s0` and `s1`. Each code was mapped to
   its single-character string and written as `{ keys = ["<s0>", "<s1>"], count = <unchanged> }`.
   Space (ASCII 32) is retained where it appears and only in this spaced-pair table.
4. Legacy `[[bigram_count]]` fields `k0`, `k1` and `[[trigram_count]]` fields `k0`, `k1`, `k2`
   were mapped the same way to key-string arrays of length 2 and 3 respectively. Bigram and
   trigram keys contain only legacy key-set symbols, not space.
5. `total_occurrences` is the legacy `char_total`, `pair_total`, `bigram_total`, or
   `trigram_total` unchanged. `retained_occurrences` is the sum of the retained entry counts in
   that table (for characters this equals `char_total` because all 30 keys are present; for
   truncated gram tables it is the sum of the retained top entries, less than the total).
6. Entry order for each gram table is the legacy order, preserved. It is already count-descending
   with ASCII-ascending tie breaks, and the core normalizes entries to the same canonical order.
   Counts are unchanged integers; `top_n = 256` is the legacy extraction cutoff and is recorded
   metadata only—the new TOML schema has no `top_n` field.

All four tables therefore have the same integer counts as the legacy payload, with only the
key encoding and field names changed. The derived fixture was re-parsed with the project's TOML
parser and the core accepted it in the CLI end-to-end test.

### `top_n = 256` and count totals

| Language | Table | Entries | `total_occurrences` | `retained_occurrences` |
|---|---|---:|---:|---:|
| Chinese | `char_counts` | 30 | 83,637,616 | 83,637,616 |
| Chinese | `pair_counts` | 256 | 99,321,965 | 97,078,902 |
| Chinese | `bigram_counts` | 256 | 67,953,166 | 66,972,914 |
| Chinese | `trigram_counts` | 256 | 53,914,245 | 36,027,445 |
| English | `char_counts` | 30 | 14,753,867 | 14,753,867 |
| English | `pair_counts` | 256 | 18,176,757 | 17,297,859 |
| English | `bigram_counts` | 256 | 11,330,935 | 10,868,145 |
| English | `trigram_counts` | 256 | 8,095,724 | 4,123,329 |

Both legacy payloads have `top_n = 256`, and each of the six gram arrays has 256 entries.

## Configuration

`config.toml` is the deterministic smoke configuration for this fixture. Its geometry, metric,
layout plan, weights, engine settings, `allowed_pain_level = 3`, and `top_k_ngrams = 10` are taken
verbatim from `examples/minimal/config.toml` (SHA-256
`ea24ed7261c0b01c8eea90836bcd054d87d059cbac10ab6d9bf8e03e6f6c4abe`). Only the veto limits are
relaxed so the real counts exercise feasible baseline and candidate fields instead of only
infeasible veto output:

```toml
finger_use_limits = [1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0]
finger_mov_limits = [1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0]
hand_use_imbalance_limit = 0.5
hand_mov_imbalance_limit = 0.5
```

This is a deterministic test configuration, not a production tuning. With
`--seed 0 --budget 64 --top-k 3` the CLI finishes successfully with
`stop_reason = "budget_exhausted"`, three feasible ranked candidates, a feasible QWERTY baseline
at rank 4, calibration evaluations 4096, and 64 search evaluations. The black-box test checks these
values and the baseline/candidate scores from the generated report.

## Data rights and reuse

The milestone specification leaves the specific source and redistributable license of the
real-bilingual acceptance fixture undecided and non-blocking. These derived count files therefore
have **unresolved data rights**: they are included for local research, validation, and test use
only, are not a production corpus, and must not be treated as cleared for redistribution. The raw
legacy cache/book payloads are not committed here. Ticket 08 may reuse this derived fixture for
its real-sample performance work; resolving fixture provenance/licensing remains a separate
decision.
