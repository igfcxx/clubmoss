#include <doctest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "_test_search_helpers.hpp"
#include "core/calibration.hpp"
#include "core/config.hpp"
#include "core/corpus.hpp"
#include "core/errors.hpp"
#include "core/evaluation.hpp"
#include "core/layout.hpp"
#include "core/problem.hpp"
#include "core/ranking.hpp"
#include "core/search.hpp"
#include "core/types.hpp"

namespace {

using namespace clubmoss;
using namespace clubmoss::testing;

auto search_with(
    const Problem& problem,
    const Calibration& calibration,
    const SearchParams& params
) -> SearchOutcome {
    return require_search(problem, calibration, params);
}

} // anonymous namespace

TEST_SUITE("search") {

    TEST_CASE("search rejects a mismatched calibration before invalid params or layout evaluation") {
        const Problem problem = problem_for(evaluation_features(), two_layout_config());
        const Calibration calibration = evaluation_calibration(problem);

        BilingualFeatures other_features = evaluation_features();
        other_features.chinese.char_counts = make_char_table({{'A', 4}, {'B', 1}});
        const Problem other_problem = problem_for(other_features, two_layout_config());
        REQUIRE_NE(other_problem.calibration_domain_id(), problem.calibration_domain_id());

        SearchParams params = make_search_params(8);
        const auto mismatch = search(other_problem, calibration, params);
        REQUIRE_FALSE(mismatch.has_value());
        CHECK_EQ(mismatch.error().category, CoreErrorCategory::CalibrationMismatch);
        CHECK_EQ(mismatch.error().code, CoreErrorCode::CalibrationDomainMismatch);
        CHECK_EQ(mismatch.error().context.field_path, "calibration");

        SearchParams limited = params;
        limited.time_limit_ms = 10;
        const auto limited_mismatch = search(other_problem, calibration, limited);
        REQUIRE_FALSE(limited_mismatch.has_value());
        CHECK_EQ(limited_mismatch.error().category, CoreErrorCategory::CalibrationMismatch);
        CHECK_EQ(limited_mismatch.error().code, CoreErrorCode::CalibrationDomainMismatch);

        params.evaluation_budget = 0;
        const auto precedence = search(other_problem, calibration, params);
        REQUIRE_FALSE(precedence.has_value());
        CHECK_EQ(precedence.error().category, CoreErrorCategory::CalibrationMismatch);

        SearchParams invalid_budget = make_search_params(8);
        invalid_budget.evaluation_budget = 0;
        const auto budget_error = search(problem, calibration, invalid_budget);
        REQUIRE_FALSE(budget_error.has_value());
        CHECK_EQ(budget_error.error().category, CoreErrorCategory::InvalidSearchParams);
        CHECK_EQ(budget_error.error().code, CoreErrorCode::BudgetNotPositive);
        CHECK_EQ(budget_error.error().context.field_path, "search.evaluation_budget");

        SearchParams invalid_top_k = make_search_params(8);
        invalid_top_k.top_k = 0;
        const auto top_k_error = search(problem, calibration, invalid_top_k);
        REQUIRE_FALSE(top_k_error.has_value());
        CHECK_EQ(top_k_error.error().category, CoreErrorCategory::InvalidSearchParams);
        CHECK_EQ(top_k_error.error().code, CoreErrorCode::TopKNotPositive);
        CHECK_EQ(top_k_error.error().context.field_path, "search.top_k");

        SearchParams invalid_penalty = make_search_params(8);
        invalid_penalty.flaw_penalty = -1.0;
        const auto penalty_error = search(problem, calibration, invalid_penalty);
        REQUIRE_FALSE(penalty_error.has_value());
        CHECK_EQ(penalty_error.error().category, CoreErrorCategory::InvalidSearchParams);
        CHECK_EQ(penalty_error.error().code, CoreErrorCode::FlawPenaltyInvalid);
        CHECK_EQ(penalty_error.error().context.field_path, "search.flaw_penalty");

        SearchParams invalid_limit = make_search_params(8);
        invalid_limit.time_limit_ms = 0;
        const auto limit_error = search(problem, calibration, invalid_limit);
        REQUIRE_FALSE(limit_error.has_value());
        CHECK_EQ(limit_error.error().category, CoreErrorCategory::InvalidSearchParams);
        CHECK_EQ(limit_error.error().code, CoreErrorCode::TimeLimitNotPositive);
        CHECK_EQ(limit_error.error().context.field_path, "search.time_limit_ms");
    }

    TEST_CASE("search surfaces a malformed calibration from the evaluation seam") {
        const Problem problem = problem_for(evaluation_features(), two_layout_config());
        Calibration calibration = evaluation_calibration(problem);
        calibration.slots[0].range = MetricRange{
            .basis = RangeBasis::Analytic,
            .min = 1.0,
            .max = 1.0,
        };

        const auto result = search(problem, calibration, make_search_params(8));
        REQUIRE_FALSE(result.has_value());
        CHECK_EQ(result.error().category, CoreErrorCategory::CalibrationMismatch);
        CHECK_EQ(result.error().code, CoreErrorCode::CalibrationRangeInvalid);
        CHECK_EQ(result.error().context.field_path, "calibration");
    }

    TEST_CASE("search is repeatable and leaves the frozen calibration untouched") {
        const Problem problem = problem_for(evaluation_features(), evaluation_config());
        const Calibration calibration = evaluation_calibration(problem);
        const Calibration before = calibration;
        const SearchParams params = make_search_params(24, 3, 7, 0.25);

        const auto first = search(problem, calibration, params);
        const auto second = search(problem, calibration, params, RunHooks{});
        REQUIRE(first.has_value());
        REQUIRE(second.has_value());
        CHECK(*first == *second);
        CHECK(calibration == before);
        CHECK_EQ(calibration.evaluations_used, before.evaluations_used);
        CHECK_EQ(first->summary.evaluations_used, 24uz);
        CHECK(first->summary.stop_reason == StopReason::BudgetExhausted);

        const Problem rebuilt_problem = problem_for(evaluation_features(), evaluation_config());
        const Calibration rebuilt_calibration = evaluation_calibration(rebuilt_problem);
        const auto rebuilt = search(rebuilt_problem, rebuilt_calibration, params);
        REQUIRE(rebuilt.has_value());
        CHECK(*rebuilt == *first);
    }

    TEST_CASE("initial population funding, partial epochs and archive counts honour the budget") {
        const Problem problem = problem_for(evaluation_features(), evaluation_config());
        const Calibration calibration = evaluation_calibration(problem);
        REQUIRE_EQ(problem.config().engine().population_size(), 16uz);

        for (const uz budget : {1uz, 15uz, 16uz, 17uz, 32uz, 33uz}) {
            CAPTURE(budget);
            const SearchParams params = make_search_params(budget, 2);
            const SearchOutcome outcome = search_with(problem, calibration, params);
            const SearchSummary& summary = outcome.summary;

            CHECK_EQ(summary.evaluations_used, budget);
            CHECK(summary.stop_reason == StopReason::BudgetExhausted);
            CHECK_EQ(summary.restarts, 0uz);
            CHECK_EQ(summary.epochs, budget <= 16uz ? 0uz : (budget - 16uz) / 16uz);
            CHECK_EQ(summary.archive_stats.inserted_count, outcome.archive.size());
            CHECK_EQ(
                summary.archive_stats.inserted_count + summary.archive_stats.duplicate_count,
                summary.evaluations_used
            );
            CHECK_EQ(summary.archive_stats.evicted_count, 0uz);
            CHECK(summary.archive_stats.truncated == false);

            if (budget <= 16uz) {
                CHECK_EQ(outcome.archive.size(), budget);
            }

            CHECK_EQ(outcome.feasible_top_k, expected_top_k(outcome, params.top_k));
            check_archive_matches_direct_evaluation(problem, calibration, outcome.archive);
            CHECK(summary.best_loss.has_value());
            CHECK_EQ(*summary.best_loss, doctest::Approx(expected_best_loss(outcome.archive, params.flaw_penalty)));
        }
    }

    TEST_CASE("a two-layout space reaches the exact feasible optimum and deduplicates generations") {
        const Problem problem = problem_for(evaluation_features(), two_layout_config());
        const Calibration calibration = evaluation_calibration(problem);
        const std::vector<EvaluatedCandidate> all = evaluate_all_layouts(problem, calibration);
        REQUIRE_EQ(all.size(), 2uz);
        REQUIRE(all[0].evaluation.feasible);
        REQUIRE(all[1].evaluation.feasible);
        const EvaluatedCandidate optimum = ranked_feasible(all, 1).front();
        const fp exhaustive_optimum = optimum.evaluation.total_score;

        {
            const SearchParams params = make_search_params(16, 5, 0, 0.01);
            const SearchOutcome outcome = search_with(problem, calibration, params);
            const SearchSummary& summary = outcome.summary;

            CHECK_EQ(summary.evaluations_used, 2uz);
            CHECK(summary.stop_reason == StopReason::SearchSpaceExhausted);
            CHECK_EQ(outcome.archive.size(), 2uz);
            CHECK_EQ(summary.archive_stats.inserted_count, 2uz);
            CHECK_EQ(summary.archive_stats.duplicate_count, 0uz);
            CHECK_EQ(summary.archive_stats.evicted_count, 0uz);
            CHECK(summary.archive_stats.truncated == false);
            CHECK_EQ(summary.epochs, 0uz);

            CHECK_EQ(outcome.feasible_top_k.size(), 2uz);
            CHECK_LT(outcome.feasible_top_k.size(), params.top_k);
            CHECK_EQ(outcome.feasible_top_k, ranked_feasible(all, params.top_k));
            REQUIRE_EQ(outcome.feasible_top_k.size(), 2uz);
            CHECK_EQ(outcome.feasible_top_k.front().layout, optimum.layout);
            const fp search_optimum = outcome.feasible_top_k.front().evaluation.total_score;
            CHECK_EQ(search_optimum - exhaustive_optimum, 0.0);
            CHECK(summary.best_loss.has_value());
            CHECK_EQ(*summary.best_loss, doctest::Approx(expected_best_loss(outcome.archive, params.flaw_penalty)));
            check_archive_matches_direct_evaluation(problem, calibration, outcome.archive);
        }

        {
            ConfigDraft config = two_layout_config();
            config.engine.population_size = 1;
            const Problem single_parent = problem_for(evaluation_features(), config);
            const Calibration single_calibration = evaluation_calibration(single_parent);
            const SearchParams params = make_search_params(2, 1, 0, 0.01);
            const SearchOutcome outcome = require_search(single_parent, single_calibration, params);
            const std::vector<EvaluatedCandidate> single_all =
                evaluate_all_layouts(single_parent, single_calibration);
            const EvaluatedCandidate single_optimum = ranked_feasible(single_all, 1).front();

            CHECK_EQ(outcome.summary.evaluations_used, 2uz);
            CHECK(outcome.summary.stop_reason == StopReason::BudgetExhausted);
            CHECK_EQ(outcome.summary.epochs, 1uz);
            CHECK_EQ(outcome.archive.size(), 2uz);
            CHECK_EQ(outcome.summary.archive_stats.duplicate_count, 0uz);
            REQUIRE_EQ(outcome.feasible_top_k.size(), 1uz);
            CHECK_EQ(outcome.feasible_top_k.front().layout, single_optimum.layout);
            const fp search_optimum = outcome.feasible_top_k.front().evaluation.total_score;
            CHECK_EQ(search_optimum - single_optimum.evaluation.total_score, 0.0);
        }
    }

    TEST_CASE("infeasible layouts stay in the archive and never enter feasible top-k") {
        const Problem problem = problem_for(evaluation_features(), mixed_feasibility_config());
        const Calibration calibration = evaluation_calibration(problem);
        const std::vector<EvaluatedCandidate> all = evaluate_all_layouts(problem, calibration);
        REQUIRE_EQ(all.size(), 2uz);
        REQUIRE(all[0].evaluation.feasible != all[1].evaluation.feasible);
        const std::vector<EvaluatedCandidate> feasible_only = ranked_feasible(all, 5);
        REQUIRE_EQ(feasible_only.size(), 1uz);

        for (const fp penalty : {0.0, 0.01, 100.0}) {
            CAPTURE(penalty);
            const SearchParams params = make_search_params(10, 5, 0, penalty);
            const SearchOutcome outcome = search_with(problem, calibration, params);
            const SearchSummary& summary = outcome.summary;

            CHECK_EQ(outcome.archive.size(), 2uz);
            CHECK_EQ(summary.evaluations_used, 2uz);
            CHECK_EQ(summary.epochs, 0uz);
            CHECK_EQ(summary.archive_stats.inserted_count, 2uz);
            CHECK_EQ(summary.archive_stats.duplicate_count, 0uz);
            CHECK_EQ(outcome.feasible_top_k, feasible_only);
            REQUIRE_EQ(outcome.feasible_top_k.size(), 1uz);
            CHECK(outcome.feasible_top_k.front().evaluation.feasible);
            CHECK(summary.best_loss.has_value());
            CHECK_EQ(*summary.best_loss, doctest::Approx(expected_best_loss(outcome.archive, penalty)));
            check_archive_matches_direct_evaluation(problem, calibration, outcome.archive);
        }
    }

    TEST_CASE("an all-infeasible population spends its full budget and succeeds with an empty top-k") {
        ConfigDraft config = all_infeasible_config();
        config.engine.population_size = 1;
        const Problem problem = problem_for(evaluation_features(), config);
        const Calibration calibration = evaluation_calibration(problem);
        const std::vector<EvaluatedCandidate> all = evaluate_all_layouts(problem, calibration);
        REQUIRE_EQ(all.size(), 2uz);
        REQUIRE(std::ranges::all_of(all, [](const EvaluatedCandidate& candidate) {
            return not candidate.evaluation.feasible;
        }));

        {
            const SearchParams params = make_search_params(1, 3, 0, 0.5);
            const SearchOutcome outcome = search_with(problem, calibration, params);
            const SearchSummary& summary = outcome.summary;

            CHECK(outcome.feasible_top_k.empty());
            CHECK(summary.stop_reason == StopReason::BudgetExhausted);
            CHECK_EQ(summary.evaluations_used, 1uz);
            CHECK_EQ(summary.epochs, 0uz);
            CHECK_EQ(outcome.archive.size(), 1uz);
            CHECK_EQ(summary.archive_stats.inserted_count, 1uz);
            CHECK_EQ(summary.archive_stats.duplicate_count, 0uz);
            CHECK(summary.best_loss.has_value());
            CHECK_EQ(*summary.best_loss, doctest::Approx(expected_best_loss(outcome.archive, params.flaw_penalty)));
            CHECK(std::ranges::all_of(outcome.archive, [](const EvaluatedCandidate& candidate) {
                return not candidate.evaluation.feasible;
            }));
            check_archive_matches_direct_evaluation(problem, calibration, outcome.archive);
        }

        {
            const SearchParams params = make_search_params(8, 3, 0, 0.5);
            const SearchOutcome outcome = search_with(problem, calibration, params);
            const SearchSummary& summary = outcome.summary;

            CHECK(outcome.feasible_top_k.empty());
            CHECK(summary.stop_reason == StopReason::SearchSpaceExhausted);
            CHECK_EQ(summary.evaluations_used, 2uz);
            CHECK_EQ(summary.epochs, 1uz);
            CHECK_EQ(outcome.archive.size(), 2uz);
            CHECK_EQ(summary.archive_stats.inserted_count, 2uz);
            CHECK_EQ(summary.archive_stats.duplicate_count, 0uz);
            CHECK(summary.best_loss.has_value());
            CHECK_EQ(*summary.best_loss, doctest::Approx(expected_best_loss(outcome.archive, params.flaw_penalty)));
            CHECK(std::ranges::all_of(outcome.archive, [](const EvaluatedCandidate& candidate) {
                return not candidate.evaluation.feasible;
            }));
            check_archive_matches_direct_evaluation(problem, calibration, outcome.archive);
        }
    }

    TEST_CASE("search keeps evolving when the first evaluated layout is infeasible") {
        ConfigDraft config = mixed_feasibility_config();
        config.engine.population_size = 1;
        const Problem problem = problem_for(evaluation_features(), config);
        const Calibration calibration = evaluation_calibration(problem);
        const std::vector<EvaluatedCandidate> all = evaluate_all_layouts(problem, calibration);
        REQUIRE_EQ(all.size(), 2uz);
        REQUIRE(all[0].evaluation.feasible != all[1].evaluation.feasible);
        const std::vector<EvaluatedCandidate> feasible_only = ranked_feasible(all, 5);
        REQUIRE_EQ(feasible_only.size(), 1uz);

        // Seed 2 makes the first funded layout the infeasible A-on-right-index placement.
        const SearchOutcome outcome = search_with(problem, calibration, make_search_params(4, 3, 2, 0.01));
        CHECK_EQ(outcome.summary.evaluations_used, 2uz);
        CHECK(outcome.summary.stop_reason == StopReason::SearchSpaceExhausted);
        REQUIRE_EQ(outcome.archive.size(), 2uz);
        CHECK(outcome.archive.front().evaluation.feasible == false);
        CHECK(outcome.archive.back().evaluation.feasible == true);
        CHECK_EQ(outcome.feasible_top_k, feasible_only);
        CHECK_EQ(outcome.summary.epochs, 1uz);
    }

    TEST_CASE("feasible top-k is the ranked feasible prefix of the archived evaluations") {
        const Problem problem = problem_for(evaluation_features(), six_layout_config());
        const Calibration calibration = evaluation_calibration(problem);
        const std::vector<EvaluatedCandidate> all = evaluate_all_layouts(problem, calibration);
        REQUIRE_EQ(all.size(), 6uz);
        REQUIRE(std::ranges::all_of(all, [](const EvaluatedCandidate& candidate) {
            return candidate.evaluation.feasible;
        }));

        const SearchParams params = make_search_params(12, 3, 0, 0.01);
        const SearchOutcome outcome = search_with(problem, calibration, params);
        const std::vector<EvaluatedCandidate> expected = ranked_feasible(all, params.top_k);
        REQUIRE_EQ(expected.size(), 3uz);

        CHECK_EQ(outcome.summary.evaluations_used, 6uz);
        CHECK(outcome.summary.stop_reason == StopReason::SearchSpaceExhausted);
        CHECK_EQ(outcome.summary.epochs, 0uz);
        CHECK_EQ(outcome.archive.size(), 6uz);
        CHECK_EQ(outcome.summary.archive_stats.inserted_count, 6uz);
        CHECK_EQ(outcome.summary.archive_stats.duplicate_count, 0uz);
        CHECK_EQ(outcome.feasible_top_k, expected);
        CHECK_EQ(outcome.feasible_top_k, expected_top_k(outcome, params.top_k));
        check_archive_matches_direct_evaluation(problem, calibration, outcome.archive);
    }

    TEST_CASE("flaw penalty steers selection without entering archived candidate scores") {
        ConfigDraft config = penalty_sensitive_config();
        config.engine.max_epochs = 1000;
        config.engine.epoch_stagnation_limit = 1000;
        const Problem problem = problem_for(evaluation_features(), config);
        const Calibration calibration = evaluation_calibration(problem);
        const SearchOutcome no_penalty = search_with(problem, calibration, make_search_params(200, 3, 0, 0.0));
        const SearchOutcome heavy_penalty =
            search_with(problem, calibration, make_search_params(200, 3, 0, 1000.0));

        REQUIRE_EQ(no_penalty.archive.size(), 200uz);
        REQUIRE_EQ(heavy_penalty.archive.size(), 200uz);
        CHECK(no_penalty.archive != heavy_penalty.archive);
        CHECK(no_penalty.feasible_top_k.empty());
        CHECK(heavy_penalty.feasible_top_k.empty());
        CHECK(no_penalty.summary.stop_reason == StopReason::BudgetExhausted);
        CHECK(heavy_penalty.summary.stop_reason == StopReason::BudgetExhausted);
        CHECK_EQ(no_penalty.summary.evaluations_used, 200uz);
        CHECK_EQ(heavy_penalty.summary.evaluations_used, 200uz);
        REQUIRE(no_penalty.summary.best_loss.has_value());
        REQUIRE(heavy_penalty.summary.best_loss.has_value());
        CHECK_EQ(*no_penalty.summary.best_loss, doctest::Approx(expected_best_loss(no_penalty.archive, 0.0)));
        CHECK_EQ(
            *heavy_penalty.summary.best_loss,
            doctest::Approx(expected_best_loss(heavy_penalty.archive, 1000.0))
        );
        CHECK_GT(*heavy_penalty.summary.best_loss, *no_penalty.summary.best_loss);
        check_archive_matches_direct_evaluation(problem, calibration, no_penalty.archive);
        check_archive_matches_direct_evaluation(problem, calibration, heavy_penalty.archive);
    }

    TEST_CASE("a zero-zone space ends after its only layout has been evaluated") {
        const Problem problem = problem_for(evaluation_features(), zero_zone_config());
        const Calibration calibration = evaluation_calibration(problem);
        const std::vector<EvaluatedCandidate> all = evaluate_all_layouts(problem, calibration);
        REQUIRE_EQ(all.size(), 1uz);

        for (const uz budget : {1uz, 10uz}) {
            CAPTURE(budget);
            const SearchParams params = make_search_params(budget, 5, 0, 0.01);
            const SearchOutcome outcome = search_with(problem, calibration, params);
            const StopReason expected_reason =
                budget == 1uz ? StopReason::BudgetExhausted : StopReason::SearchSpaceExhausted;
            CHECK(outcome.summary.stop_reason == expected_reason);
            CHECK_EQ(outcome.summary.evaluations_used, 1uz);
            CHECK_EQ(outcome.summary.epochs, 0uz);
            CHECK_EQ(outcome.archive.size(), 1uz);
            CHECK_EQ(outcome.summary.archive_stats.inserted_count, 1uz);
            CHECK_EQ(outcome.summary.archive_stats.duplicate_count, 0uz);
            CHECK_EQ(outcome.feasible_top_k, ranked_feasible(all, params.top_k));
        }
    }

    TEST_CASE("the 14,400-layout fixture records exact-optimum gap and top-k hits") {
        const Problem problem = problem_for(search_features(), two_zone_config());
        auto calibration_result = calibrate(problem);
        REQUIRE(calibration_result.has_value());
        const Calibration calibration = std::move(*calibration_result);

        const std::vector<Layout> layouts = enumerate_layouts(problem.config().layout());
        REQUIRE_EQ(layouts.size(), 14400uz);
        std::vector<EvaluatedCandidate> exhaustive;
        exhaustive.reserve(layouts.size());
        for (const Layout& layout : layouts) {
            auto evaluation = evaluate(problem, calibration, layout);
            REQUIRE(evaluation.has_value());
            CHECK(evaluation->feasible);
            exhaustive.push_back(EvaluatedCandidate{
                .layout = layout,
                .evaluation = std::move(*evaluation),
            });
        }
        std::ranges::sort(exhaustive, [](const EvaluatedCandidate& left, const EvaluatedCandidate& right) {
            return rank_before(left, right);
        });
        REQUIRE_EQ(exhaustive.size(), 14400uz);
        const EvaluatedCandidate& exact_best = exhaustive.front();
        const std::vector<EvaluatedCandidate> exact_top_5(exhaustive.begin(), exhaustive.begin() + 5);

        const SearchParams params = make_search_params(4800, 5, 0, 0.01);
        const SearchOutcome outcome = search_with(problem, calibration, params);
        REQUIRE_EQ(outcome.feasible_top_k.size(), 5uz);
        CHECK_EQ(outcome.summary.evaluations_used, 4800uz);
        CHECK(outcome.summary.stop_reason == StopReason::BudgetExhausted);
        CHECK_EQ(outcome.feasible_top_k, expected_top_k(outcome, params.top_k));
        for (const EvaluatedCandidate& candidate : outcome.feasible_top_k) {
            CHECK(candidate.evaluation.feasible);
        }
        CHECK(outcome.summary.best_loss.has_value());
        CHECK_EQ(*outcome.summary.best_loss, doctest::Approx(expected_best_loss(outcome.archive, params.flaw_penalty)));
        CHECK_EQ(
            outcome.summary.archive_stats.inserted_count + outcome.summary.archive_stats.duplicate_count,
            outcome.summary.evaluations_used
        );
        CHECK_EQ(outcome.archive.size(), outcome.summary.archive_stats.inserted_count);

        const EvaluatedCandidate& search_best = outcome.feasible_top_k.front();
        const fp gap = search_best.evaluation.total_score - exact_best.evaluation.total_score;
        CHECK_GE(gap, -1.0e-12);
        uz top_k_hits = 0;
        for (const EvaluatedCandidate& candidate : outcome.feasible_top_k) {
            const bool exact_hit = std::ranges::any_of(exact_top_5, [&candidate](const EvaluatedCandidate& exact) {
                return candidate.layout == exact.layout;
            });
            if (exact_hit) {
                ++top_k_hits;
            }
        }
        MESSAGE("exact optimum total_score: " << exact_best.evaluation.total_score);
        MESSAGE("search optimum total_score: " << search_best.evaluation.total_score);
        MESSAGE("search optimum gap: " << gap);
        MESSAGE("top-k layout hits against exhaustive top-5: " << top_k_hits << " / 5");
        MESSAGE("archive size: " << outcome.archive.size());
        CHECK_LE(top_k_hits, 5uz);
    }

}
