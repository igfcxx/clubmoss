"""Focused self-checks for the M0 release baseline harness.

Run with the bundled Python 3.12:

    python -m unittest discover -s benchmarks/m0 -p "test_*.py"
"""

from __future__ import annotations

import copy
import importlib.util
import pathlib
import sys
import tomllib
import unittest


HERE = pathlib.Path(__file__).resolve().parent
REPO_ROOT = HERE.parents[1]
MODULE_PATH = HERE / "bench.py"
SPEC = importlib.util.spec_from_file_location("clubmoss_m0_bench", MODULE_PATH)
assert SPEC is not None and SPEC.loader is not None
bench = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = bench
SPEC.loader.exec_module(bench)


class QuantileTests(unittest.TestCase):

    def test_summary_uses_r7_linear_quantiles_and_unscaled_mad(self) -> None:
        stats = bench.summarize([5.0, 1.0, 4.0, 2.0, 3.0])
        self.assertEqual(stats["n"], 5)
        self.assertEqual(stats["median_ms"], 3.0)
        self.assertEqual(stats["q1_ms"], 2.0)
        self.assertEqual(stats["q3_ms"], 4.0)
        self.assertEqual(stats["iqr_ms"], 2.0)
        self.assertEqual(stats["min_ms"], 1.0)
        self.assertEqual(stats["max_ms"], 5.0)
        self.assertEqual(stats["mad_ms"], 1.0)

    def test_even_sample_quantiles_interpolate_between_order_statistics(self) -> None:
        stats = bench.summarize([1.0, 2.0, 3.0, 4.0])
        self.assertAlmostEqual(stats["median_ms"], 2.5)
        self.assertAlmostEqual(stats["q1_ms"], 1.75)
        self.assertAlmostEqual(stats["q3_ms"], 3.25)
        self.assertAlmostEqual(stats["iqr_ms"], 1.5)


class PairedChangeTests(unittest.TestCase):

    def test_paired_change_is_a_minus_b_over_a_in_percent(self) -> None:
        pairs = [(10.0, 9.0), (10.0, 11.0), (10.0, 10.0), (10.0, 8.0), (10.0, 12.0)]
        stats = bench.paired_change_stats(pairs)
        self.assertEqual(stats["n"], 5)
        self.assertEqual(
            stats["changes_percent"],
            [10.0, -10.0, 0.0, 20.0, -20.0],
        )
        self.assertAlmostEqual(stats["median_percent"], 0.0)
        self.assertAlmostEqual(stats["q1_percent"], -10.0)
        self.assertAlmostEqual(stats["q3_percent"], 10.0)
        self.assertAlmostEqual(stats["iqr_percent"], 20.0)
        self.assertAlmostEqual(stats["min_percent"], -20.0)
        self.assertAlmostEqual(stats["max_percent"], 20.0)
        self.assertEqual(stats["a_faster"], 2)
        self.assertEqual(stats["b_faster"], 2)
        self.assertEqual(stats["ties"], 1)


class SemanticDigestTests(unittest.TestCase):

    def _report(self) -> dict:
        return {
            "format_version": 1,
            "inputs": {
                "config_path": "benchmarks/m0/config.toml",
                "config_sha256": "a" * 64,
                "features_path": "examples/real-bilingual/features.toml",
                "features_sha256": "b" * 64,
            },
            "search": {"seed": "0", "evaluation_budget": 4800},
            "summary": {"stop_reason": "budget_exhausted", "feasible_count": 5},
            "timings": {"search_ms": 1.0, "cli_elapsed_ms": 2.0},
            "baseline": {"rank": 6, "total_score": 1.5},
            "candidates": [
                {"rank": 1, "total_score": 0.5, "layout": ["A", "B"]},
                {"rank": 2, "total_score": 0.6, "layout": ["B", "A"]},
            ],
        }

    def test_only_input_paths_and_timings_are_excluded(self) -> None:
        left = self._report()
        right = copy.deepcopy(left)
        right["inputs"]["config_path"] = "C:/elsewhere/config.toml"
        right["inputs"]["features_path"] = "C:/elsewhere/features.toml"
        right["timings"] = {"search_ms": 999.0, "cli_elapsed_ms": 1000.0}
        self.assertEqual(bench.semantic_digest(left), bench.semantic_digest(right))
        payload = bench.semantic_payload(left)
        self.assertNotIn("timings", payload)
        self.assertNotIn("config_path", payload["inputs"])
        self.assertNotIn("features_path", payload["inputs"])
        self.assertEqual(payload["inputs"]["config_sha256"], "a" * 64)

    def test_any_semantic_difference_changes_the_digest(self) -> None:
        left = self._report()
        base = bench.semantic_digest(left)
        for mutate in (
            lambda r: r["summary"].__setitem__("stop_reason", "epoch_stagnation"),
            lambda r: r["summary"].__setitem__("feasible_count", 4),
            lambda r: r["baseline"].__setitem__("rank", 5),
            lambda r: r["candidates"][1].__setitem__("total_score", 0.61),
            lambda r: r["candidates"].reverse(),
            lambda r: r["search"].__setitem__("seed", "1"),
        ):
            changed = copy.deepcopy(left)
            mutate(changed)
            self.assertNotEqual(base, bench.semantic_digest(changed))

    def test_semantic_fingerprint_shares_digest_and_payload(self) -> None:
        report = self._report()
        digest, payload = bench.semantic_fingerprint(report)
        self.assertEqual(digest, bench.semantic_digest(report))
        self.assertEqual(payload, bench.semantic_payload(report))


class ScheduleTests(unittest.TestCase):

    def test_schedule_has_five_rounds_of_five_adjacent_pairs_per_scenario(self) -> None:
        schedule = bench.build_schedule("cold")
        self.assertEqual(len(schedule), 50)
        self.assertEqual(sum(1 for r in schedule if r["side"] == "A"), 25)
        self.assertEqual(sum(1 for r in schedule if r["side"] == "B"), 25)
        self.assertEqual(len({r["sample_id"] for r in schedule}), 50)
        self.assertEqual(len({r["pair_id"] for r in schedule}), 25)
        self.assertEqual(len({r["logical_pair"] for r in schedule}), 5)

        for index in range(0, len(schedule), 2):
            first, second = schedule[index], schedule[index + 1]
            self.assertEqual(first["pair_id"], second["pair_id"])
            self.assertEqual({first["side"], second["side"]}, {"A", "B"})
            self.assertEqual(first["order"], second["order"])
            if first["order"] == "A-first":
                self.assertEqual((first["side"], second["side"]), ("A", "B"))
            else:
                self.assertEqual((first["side"], second["side"]), ("B", "A"))

    def test_every_logical_pair_sees_both_orderings_across_rounds(self) -> None:
        schedule = bench.build_schedule("warm")
        for logical_pair in range(5):
            orders = {
                r["order"]
                for r in schedule
                if r["logical_pair"] == logical_pair and r["side"] == "A"
            }
            self.assertEqual(orders, {"A-first", "B-first"})

    def test_cold_and_warm_use_disjoint_sample_ids(self) -> None:
        cold = {r["sample_id"] for r in bench.build_schedule("cold")}
        warm = {r["sample_id"] for r in bench.build_schedule("warm")}
        self.assertFalse(cold & warm)
        self.assertEqual(len(cold | warm), 100)


class ConfigAndFixtureTests(unittest.TestCase):

    def test_benchmark_config_changes_only_engine_epoch_and_stagnation_limits(self) -> None:
        benchmark = (HERE / "config.toml").read_text(encoding="utf-8")
        example = (REPO_ROOT / "examples" / "real-bilingual" / "config.toml").read_text(encoding="utf-8")
        old = "max_epochs = 5\nepoch_stagnation_limit = 2"
        new = "max_epochs = 1000\nepoch_stagnation_limit = 1000"
        self.assertEqual(example.count(old), 1)
        self.assertEqual(benchmark, example.replace(old, new))
        engine = bench.parse_engine_section(benchmark)
        self.assertEqual(engine, bench.ENGINE_EXPECTED)
        self.assertEqual(engine["population_size"], 16)
        self.assertEqual(engine["max_restarts"], 0)

    def test_feature_summary_checks_retained_occurrences_equal_entry_counts(self) -> None:
        features = {
            "format_version": 1,
            "chinese": {
                "char_counts": {
                    "total_occurrences": 10,
                    "retained_occurrences": 10,
                    "entries": [{"key": "A", "count": 6}, {"key": "B", "count": 4}],
                },
                "pair_counts": {"total_occurrences": 1, "retained_occurrences": 1, "entries": [{"keys": ["A", "B"], "count": 1}]},
                "bigram_counts": {"total_occurrences": 1, "retained_occurrences": 1, "entries": [{"keys": ["A", "B"], "count": 1}]},
                "trigram_counts": {"total_occurrences": 1, "retained_occurrences": 1, "entries": [{"keys": ["A", "B", "C"], "count": 1}]},
            },
            "english": {
                "char_counts": {
                    "total_occurrences": 10,
                    "retained_occurrences": 5,
                    "entries": [{"keys": ["A", "B"], "count": 5}],
                },
                "pair_counts": {"total_occurrences": 1, "retained_occurrences": 1, "entries": [{"keys": ["A", "B"], "count": 1}]},
                "bigram_counts": {"total_occurrences": 1, "retained_occurrences": 1, "entries": [{"keys": ["A", "B"], "count": 1}]},
                "trigram_counts": {"total_occurrences": 1, "retained_occurrences": 1, "entries": [{"keys": ["A", "B", "C"], "count": 1}]},
            },
        }
        summary = bench.summarize_features(features)
        self.assertEqual(summary["chinese"]["char_counts"]["entries"], 2)
        self.assertEqual(summary["chinese"]["char_counts"]["sum_of_counts"], 10)
        self.assertEqual(summary["chinese"]["char_counts"]["retained_occurrences"], 10)
        self.assertEqual(summary["english"]["char_counts"]["sum_of_counts"], 5)

        broken = copy.deepcopy(features)
        broken["chinese"]["char_counts"]["retained_occurrences"] = 11
        with self.assertRaises(ValueError):
            bench.summarize_features(broken)


if __name__ == "__main__":
    unittest.main()
