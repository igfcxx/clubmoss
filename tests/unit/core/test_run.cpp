#include <doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <type_traits>
#include <utility>
#include <vector>

#include "_test_evaluation_helpers.hpp"
#include "_test_fixture_helpers.hpp"
#include "_test_search_helpers.hpp"
#include "core/calibration.hpp"
#include "core/config.hpp"
#include "core/errors.hpp"
#include "core/layout.hpp"
#include "core/problem.hpp"
#include "core/ranking.hpp"
#include "core/run.hpp"
#include "core/search.hpp"
#include "core/types.hpp"

namespace {

using namespace clubmoss;
using namespace clubmoss::testing;

auto complete_run_request() -> RunRequest {
    return RunRequest{
        .features = evaluation_features(),
        .config = six_layout_config(),
        .params = make_search_params(18, 3, 42),
    };
}

auto qwerty_infeasible_config() -> ConfigDraft {
    ConfigDraft config = six_layout_config();
    config.limits.finger_use_limits[std::to_underlying(Finger::RightMiddle)] = 0.5;
    return config;
}

struct ScriptedClock {
    std::vector<fp> readings;
    uz calls{};

    auto hook() -> std::function<fp()> {
        return [this]() -> fp {
            const uz index = std::min(calls, readings.size() - 1);
            ++calls;
            return readings[index];
        };
    }
};

struct ScriptedCancel {
    uz trigger_call{};
    uz calls{};

    auto hook() -> std::function<bool()> {
        return [this]() -> bool {
            ++calls;
            return trigger_call != 0 and calls >= trigger_call;
        };
    }
};

struct ProgressLog {
    std::vector<ProgressSnapshot> snapshots;

    auto hook() -> std::function<void(const ProgressSnapshot&)> {
        return [this](const ProgressSnapshot& snapshot) {
            snapshots.push_back(snapshot);
        };
    }
};

auto same_char_table(const CharTableDraft& left, const CharTableDraft& right) -> bool {
    if (left.total_occurrences != right.total_occurrences
        or left.retained_occurrences != right.retained_occurrences
        or left.entries.size() != right.entries.size()) {
        return false;
    }
    for (uz index = 0; index < left.entries.size(); ++index) {
        if (left.entries[index].key != right.entries[index].key
            or left.entries[index].count != right.entries[index].count) {
            return false;
        }
    }
    return true;
}

auto same_gram_table(const GramTableDraft& left, const GramTableDraft& right) -> bool {
    if (left.total_occurrences != right.total_occurrences
        or left.retained_occurrences != right.retained_occurrences
        or left.entries.size() != right.entries.size()) {
        return false;
    }
    for (uz index = 0; index < left.entries.size(); ++index) {
        if (left.entries[index].keys != right.entries[index].keys
            or left.entries[index].count != right.entries[index].count) {
            return false;
        }
    }
    return true;
}

auto same_profile(const ProfileDraft& left, const ProfileDraft& right) -> bool {
    return same_char_table(left.char_counts, right.char_counts)
           and same_gram_table(left.pair_counts, right.pair_counts)
           and same_gram_table(left.bigram_counts, right.bigram_counts)
           and same_gram_table(left.trigram_counts, right.trigram_counts);
}

auto same_features(const BilingualFeatures& left, const BilingualFeatures& right) -> bool {
    return same_profile(left.chinese, right.chinese) and same_profile(left.english, right.english);
}

auto same_layout_draft(const LayoutDraft& left, const LayoutDraft& right) -> bool {
    if (left.fixed_keys.size() != right.fixed_keys.size()
        or left.zones.size() != right.zones.size()) {
        return false;
    }
    for (uz index = 0; index < left.fixed_keys.size(); ++index) {
        if (left.fixed_keys[index].pos != right.fixed_keys[index].pos
            or left.fixed_keys[index].val != right.fixed_keys[index].val) {
            return false;
        }
    }
    for (uz index = 0; index < left.zones.size(); ++index) {
        if (left.zones[index].positions != right.zones[index].positions
            or left.zones[index].values != right.zones[index].values) {
            return false;
        }
    }
    return true;
}

auto same_config_draft(const ConfigDraft& left, const ConfigDraft& right) -> bool {
    return same_layout_draft(left.layout, right.layout)
           and left.metric.key_costs == right.metric.key_costs
           and left.metric.coordinates == right.metric.coordinates
           and left.metric.fingers == right.metric.fingers
           and left.metric.finger_bases == right.metric.finger_bases
           and left.metric.pain_levels == right.metric.pain_levels
           and left.metric.pain_costs == right.metric.pain_costs
           and left.limits.finger_use_limits == right.limits.finger_use_limits
           and left.limits.finger_mov_limits == right.limits.finger_mov_limits
           and left.limits.hand_use_imbalance_limit == right.limits.hand_use_imbalance_limit
           and left.limits.hand_mov_imbalance_limit == right.limits.hand_mov_imbalance_limit
           and left.limits.allowed_pain_level == right.limits.allowed_pain_level
           and left.limits.top_k_ngrams == right.limits.top_k_ngrams
           and left.weights.weights == right.weights.weights
           and left.engine.population_size == right.engine.population_size
           and left.engine.max_epochs == right.engine.max_epochs
           and left.engine.epoch_stagnation_limit == right.engine.epoch_stagnation_limit
           and left.engine.max_restarts == right.engine.max_restarts;
}

auto same_search_params(const SearchParams& left, const SearchParams& right) -> bool {
    return left.seed == right.seed
           and left.evaluation_budget == right.evaluation_budget
           and left.top_k == right.top_k
           and left.flaw_penalty == right.flaw_penalty
           and left.time_limit_ms == right.time_limit_ms;
}

} // anonymous namespace

TEST_SUITE("run") {

    TEST_CASE("RunResult allows validated construction while keeping fields read-only") {
        static_assert(not std::is_default_constructible_v<RunResult>);
        CHECK(std::is_constructible_v<
              RunResult,
              Config,
              SearchParams,
              Calibration,
              BaselineResult,
              std::vector<RankedCandidate>,
              SearchSummary,
              RunStats>);
        static_assert(std::is_same_v<decltype(std::declval<RunResult&>().config()), const Config&>);
        static_assert(std::is_same_v<decltype(std::declval<RunResult&>().params()), const SearchParams&>);
        static_assert(std::is_same_v<decltype(std::declval<RunResult&>().calibration()), const Calibration&>);
        static_assert(std::is_same_v<decltype(std::declval<RunResult&>().baseline()), const BaselineResult&>);
        static_assert(std::is_same_v<
                      decltype(std::declval<RunResult&>().ranked_candidates()),
                      const std::vector<RankedCandidate>&>);
        static_assert(std::is_same_v<decltype(std::declval<RunResult&>().search()), const SearchSummary&>);
        static_assert(std::is_same_v<decltype(std::declval<RunResult&>().stats()), const RunStats&>);
    }

    TEST_CASE("run produces a complete result from raw bilingual inputs") {
        const RunRequest request = complete_run_request();
        auto result = run(request);
        REQUIRE(result.has_value());

        const auto problem = build_problem(request.features, request.config);
        REQUIRE(problem.has_value());
        const auto calibration = calibrate(*problem);
        REQUIRE(calibration.has_value());

        CHECK_EQ(result->config().engine().population_size(), 6uz);
        CHECK_EQ(result->params().seed, 42ULL);
        CHECK_EQ(result->calibration(), *calibration);
        CHECK_EQ(result->baseline().layout, Layout::qwerty());
        CHECK(result->baseline().evaluation.feasible);
        CHECK_EQ(
            result->baseline().evaluation,
            evaluate(*problem, result->calibration(), Layout::qwerty()).value()
        );
        CHECK_LE(result->ranked_candidates().size(), request.params.top_k);
        CHECK_EQ(result->search().evaluations_used, result->stats().search_evaluations);
        CHECK_EQ(result->stats().calibration_evaluations, calibration->evaluations_used);
        CHECK_GE(result->stats().validation_problem_ms, 0.0);
        CHECK_GE(result->stats().calibration_ms, 0.0);
        CHECK_GE(result->stats().baseline_ms, 0.0);
        CHECK_GE(result->stats().search_ms, 0.0);
        CHECK_GE(result->stats().ranking_finalization_ms, 0.0);
        CHECK_GE(result->stats().total_ms, 0.0);
    }

    TEST_CASE("run shares one problem and calibration across baseline and ranked candidates") {
        const RunRequest request = complete_run_request();
        auto result = run(request);
        REQUIRE(result.has_value());

        const auto problem = build_problem(request.features, request.config);
        REQUIRE(problem.has_value());
        const auto calibration = calibrate(*problem);
        REQUIRE(calibration.has_value());
        auto expected_baseline = evaluate_baseline(*problem, *calibration);
        REQUIRE(expected_baseline.has_value());
        auto direct_search = search(*problem, *calibration, request.params);
        REQUIRE(direct_search.has_value());

        const auto expected_ranked =
            rank_feasible(direct_search->feasible_top_k, &*expected_baseline);
        CHECK_EQ(result->calibration(), *calibration);
        CHECK_EQ(result->baseline(), *expected_baseline);
        CHECK_EQ(result->ranked_candidates(), expected_ranked);
        CHECK_EQ(result->search(), direct_search->summary);
        CHECK_EQ(result->ranked_candidates().size(), direct_search->feasible_top_k.size());
        CHECK_NE(result->stats().calibration_evaluations, result->stats().search_evaluations);
        CHECK_EQ(result->stats().calibration_evaluations, calibration->evaluations_used);
        CHECK_EQ(result->stats().search_evaluations, direct_search->summary.evaluations_used);
        REQUIRE(result->baseline().rank.has_value());

        bool earlier_candidate = false;
        bool later_candidate = false;
        bool shifted_candidate = false;
        const auto unshifted = rank_feasible(direct_search->feasible_top_k);
        for (const RankedCandidate& ranked : result->ranked_candidates()) {
            CHECK_EQ(
                ranked.candidate.evaluation,
                evaluate(*problem, *calibration, ranked.candidate.layout).value()
            );
            if (ranked.rank < *result->baseline().rank) {
                earlier_candidate = true;
            }
            if (ranked.rank > *result->baseline().rank) {
                later_candidate = true;
            }
            const auto before = std::ranges::find(
                unshifted,
                ranked.candidate.layout,
                [](const RankedCandidate& candidate) {
                    return candidate.candidate.layout;
                }
            );
            REQUIRE(before != unshifted.end());
            if (ranked.rank != before->rank) {
                shifted_candidate = true;
            }
        }
        CHECK(earlier_candidate);
        CHECK(later_candidate);
        CHECK(shifted_candidate);
    }

    TEST_CASE("infeasible QWERTY keeps its full evaluation but receives no rank") {
        const RunRequest request{
            .features = evaluation_features(),
            .config = qwerty_infeasible_config(),
            .params = make_search_params(18, 3, 42),
        };
        auto result = run(request);
        REQUIRE(result.has_value());

        const auto problem = build_problem(request.features, request.config);
        REQUIRE(problem.has_value());
        const auto calibration = calibrate(*problem);
        REQUIRE(calibration.has_value());
        const auto qwerty_evaluation = evaluate(*problem, *calibration, Layout::qwerty());
        REQUIRE(qwerty_evaluation.has_value());
        const auto direct_search = search(*problem, *calibration, request.params);
        REQUIRE(direct_search.has_value());
        BaselineResult expected_baseline{
            .layout = Layout::qwerty(),
            .evaluation = *qwerty_evaluation,
            .rank = std::nullopt,
        };
        const auto expected_ranked =
            rank_feasible(direct_search->feasible_top_k, &expected_baseline);

        CHECK_FALSE(result->baseline().evaluation.feasible);
        CHECK_GT(result->baseline().evaluation.violation_count, 0uz);
        CHECK_EQ(result->baseline().evaluation, *qwerty_evaluation);
        CHECK_FALSE(result->baseline().rank.has_value());
        CHECK_FALSE(expected_baseline.rank.has_value());
        CHECK_FALSE(result->ranked_candidates().empty());
        CHECK_EQ(result->ranked_candidates(), expected_ranked);
        for (const RankedCandidate& ranked : result->ranked_candidates()) {
            CHECK(ranked.candidate.evaluation.feasible);
            CHECK_NE(ranked.candidate.layout, Layout::qwerty());
        }
        CHECK(std::ranges::any_of(
            direct_search->archive,
            [](const EvaluatedCandidate& candidate) {
                return candidate.layout == Layout::qwerty()
                       and not candidate.evaluation.feasible;
            }
        ));
        CHECK(std::ranges::none_of(
            result->ranked_candidates(),
            [](const RankedCandidate& candidate) {
                return not candidate.candidate.evaluation.feasible;
            }
        ));
    }

    TEST_CASE("run returns a normal result when no layout is feasible") {
        const RunRequest request{
            .features = evaluation_features(),
            .config = all_infeasible_config(),
            .params = make_search_params(8, 5, 7),
        };
        auto result = run(request);
        REQUIRE(result.has_value());
        CHECK_FALSE(result->baseline().evaluation.feasible);
        CHECK_FALSE(result->baseline().rank.has_value());
        CHECK(result->ranked_candidates().empty());
        CHECK_EQ(result->search().stop_reason, StopReason::SearchSpaceExhausted);
        CHECK_EQ(result->search().evaluations_used, 2uz);
        CHECK_EQ(result->stats().search_evaluations, 2uz);
        CHECK_EQ(result->stats().calibration_evaluations, result->calibration().evaluations_used);
        CHECK_GT(result->stats().calibration_evaluations, 0uz);
    }

    TEST_CASE("run returns fewer than the requested top-k when the feasible space is exhausted") {
        RunRequest request = complete_run_request();
        request.params = make_search_params(18, 10, 42);
        auto result = run(request);
        REQUIRE(result.has_value());
        CHECK_EQ(result->params().top_k, 10uz);
        REQUIRE_EQ(result->ranked_candidates().size(), 6uz);
        CHECK_LT(result->ranked_candidates().size(), request.params.top_k);
        CHECK_EQ(result->search().stop_reason, StopReason::SearchSpaceExhausted);

        const auto problem = build_problem(request.features, request.config);
        REQUIRE(problem.has_value());
        const auto calibration = calibrate(*problem);
        REQUIRE(calibration.has_value());
        const auto direct_search = search(*problem, *calibration, request.params);
        REQUIRE(direct_search.has_value());
        CHECK_EQ(result->search(), direct_search->summary);
        CHECK_EQ(result->ranked_candidates().size(), direct_search->feasible_top_k.size());
    }

    TEST_CASE("a feasible QWERTY candidate does not replace the separately ranked baseline") {
        RunRequest request = complete_run_request();
        request.params = make_search_params(18, 10, 42);
        auto result = run(request);
        REQUIRE(result.has_value());
        REQUIRE(result->baseline().rank.has_value());

        const auto qwerty_candidate = std::ranges::find(
            result->ranked_candidates(),
            Layout::qwerty(),
            [](const RankedCandidate& candidate) {
                return candidate.candidate.layout;
            }
        );
        REQUIRE(qwerty_candidate != result->ranked_candidates().end());
        CHECK_EQ(result->baseline().layout, Layout::qwerty());
        CHECK_EQ(result->baseline().evaluation, qwerty_candidate->candidate.evaluation);
        CHECK_EQ(*result->baseline().rank, qwerty_candidate->rank);
        CHECK_EQ(result->ranked_candidates().size(), 6uz);
    }

    TEST_CASE("run excludes duplicate layout content after repeated evaluations") {
        RunRequest request = complete_run_request();
        request.config.engine = EngineConfigDraft{
            .population_size = 2,
            .max_epochs = 50,
            .epoch_stagnation_limit = 50,
            .max_restarts = 0,
        };
        request.params = make_search_params(30, 10, 7);
        auto result = run(request);
        REQUIRE(result.has_value());
        CHECK_GT(result->search().archive_stats.duplicate_count, 0uz);
        CHECK_LT(
            result->search().archive_stats.inserted_count,
            result->search().evaluations_used
        );

        std::set<std::array<char, KEY_COUNT>> seen;
        for (const RankedCandidate& ranked : result->ranked_candidates()) {
            CHECK(ranked.candidate.evaluation.feasible);
            CHECK(seen.insert(ranked.candidate.layout.raw_values()).second);
        }
        CHECK_LE(result->ranked_candidates().size(), 6uz);

        const auto problem = build_problem(request.features, request.config);
        REQUIRE(problem.has_value());
        const auto calibration = calibrate(*problem);
        REQUIRE(calibration.has_value());
        auto expected_baseline = evaluate_baseline(*problem, *calibration);
        REQUIRE(expected_baseline.has_value());
        const auto direct_search = search(*problem, *calibration, request.params);
        REQUIRE(direct_search.has_value());
        CHECK_EQ(
            result->ranked_candidates(),
            rank_feasible(direct_search->feasible_top_k, &*expected_baseline)
        );
        CHECK_EQ(result->baseline(), *expected_baseline);
    }

    TEST_CASE("run forwards search hooks and returns partial results on timeout and cancellation") {
        SUBCASE("the injected clock reaches the time limit after one evaluation") {
            RunRequest request = complete_run_request();
            request.params.time_limit_ms = 10;
            ScriptedClock clock{{100.0, 100.0, 105.0, 111.0}};
            ProgressLog progress;
            const RunHooks hooks{
                .monotonic_clock_ms = clock.hook(),
                .cancel_requested = {},
                .progress = progress.hook(),
            };

            auto result = run(request, hooks);
            REQUIRE(result.has_value());
            CHECK_EQ(result->search().stop_reason, StopReason::TimeLimitExceeded);
            CHECK_EQ(result->search().evaluations_used, 1uz);
            CHECK_EQ(result->stats().search_evaluations, 1uz);
            CHECK_EQ(result->search().archive_stats.inserted_count, 1uz);
            REQUIRE_FALSE(result->ranked_candidates().empty());

            const auto problem = build_problem(request.features, request.config);
            REQUIRE(problem.has_value());
            const auto calibration = calibrate(*problem);
            REQUIRE(calibration.has_value());
            auto expected_baseline = evaluate_baseline(*problem, *calibration);
            REQUIRE(expected_baseline.has_value());
            ScriptedClock direct_clock{{100.0, 100.0, 105.0, 111.0}};
            ProgressLog direct_progress;
            const RunHooks direct_hooks{
                .monotonic_clock_ms = direct_clock.hook(),
                .cancel_requested = {},
                .progress = direct_progress.hook(),
            };
            const auto direct = search(*problem, *calibration, request.params, direct_hooks);
            REQUIRE(direct.has_value());
            CHECK_EQ(result->search(), direct->summary);
            CHECK_EQ(clock.calls, direct_clock.calls);
            CHECK_EQ(progress.snapshots, direct_progress.snapshots);
            CHECK_EQ(
                result->ranked_candidates(),
                rank_feasible(direct->feasible_top_k, &*expected_baseline)
            );
            CHECK_EQ(result->baseline(), *expected_baseline);
            for (const ProgressSnapshot& snapshot : progress.snapshots) {
                CHECK_EQ(snapshot.phase, RunPhase::Search);
            }
        }

        SUBCASE("cancellation stops after two initial evaluations and the clock is untouched") {
            const RunRequest request = complete_run_request();
            ScriptedCancel cancel{.trigger_call = 4};
            ScriptedClock idle_clock{{0.0}};
            ProgressLog progress;
            const RunHooks hooks{
                .monotonic_clock_ms = idle_clock.hook(),
                .cancel_requested = cancel.hook(),
                .progress = progress.hook(),
            };

            auto result = run(request, hooks);
            REQUIRE(result.has_value());
            CHECK_EQ(result->search().stop_reason, StopReason::Cancelled);
            CHECK_EQ(result->search().evaluations_used, 2uz);
            CHECK_EQ(result->stats().search_evaluations, 2uz);
            CHECK_EQ(result->search().archive_stats.inserted_count, 2uz);
            CHECK_EQ(idle_clock.calls, 0uz);
            REQUIRE_EQ(result->ranked_candidates().size(), 2uz);

            const auto problem = build_problem(request.features, request.config);
            REQUIRE(problem.has_value());
            const auto calibration = calibrate(*problem);
            REQUIRE(calibration.has_value());
            auto expected_baseline = evaluate_baseline(*problem, *calibration);
            REQUIRE(expected_baseline.has_value());
            ScriptedCancel direct_cancel{.trigger_call = 4};
            ScriptedClock direct_idle_clock{{0.0}};
            ProgressLog direct_progress;
            const RunHooks direct_hooks{
                .monotonic_clock_ms = direct_idle_clock.hook(),
                .cancel_requested = direct_cancel.hook(),
                .progress = direct_progress.hook(),
            };
            const auto direct = search(*problem, *calibration, request.params, direct_hooks);
            REQUIRE(direct.has_value());
            CHECK_EQ(result->search(), direct->summary);
            CHECK_EQ(cancel.calls, direct_cancel.calls);
            CHECK_EQ(direct_idle_clock.calls, 0uz);
            CHECK_EQ(progress.snapshots, direct_progress.snapshots);
            CHECK_EQ(
                result->ranked_candidates(),
                rank_feasible(direct->feasible_top_k, &*expected_baseline)
            );
            CHECK_EQ(result->baseline(), *expected_baseline);
            for (const ProgressSnapshot& snapshot : progress.snapshots) {
                CHECK_EQ(snapshot.phase, RunPhase::Search);
            }
        }
    }

    TEST_CASE("run propagates structured failures without returning a partial result") {
        SUBCASE("invalid features fail before any result is produced") {
            RunRequest request = complete_run_request();
            request.features.chinese.pair_counts.retained_occurrences += 1;
            const auto expected = build_problem(request.features, request.config);
            REQUIRE_FALSE(expected.has_value());
            CHECK_EQ(expected.error().category, CoreErrorCategory::InvalidFeatures);
            const auto result = run(request);
            REQUIRE_FALSE(result.has_value());
            CHECK_EQ(result.error(), expected.error());
        }

        SUBCASE("invalid config fails before any result is produced") {
            RunRequest request = complete_run_request();
            request.config.engine.population_size = 0;
            const auto expected = build_problem(request.features, request.config);
            REQUIRE_FALSE(expected.has_value());
            CHECK_EQ(expected.error().category, CoreErrorCategory::InvalidConfig);
            const auto result = run(request);
            REQUIRE_FALSE(result.has_value());
            CHECK_EQ(result.error(), expected.error());
        }

        SUBCASE("a plan that rejects QWERTY reports invalid baseline") {
            RunRequest request = complete_run_request();
            REQUIRE_GE(request.config.layout.fixed_keys.size(), 2uz);
            std::swap(
                request.config.layout.fixed_keys[0].val,
                request.config.layout.fixed_keys[1].val
            );
            const auto expected = build_problem(request.features, request.config);
            REQUIRE_FALSE(expected.has_value());
            CHECK_EQ(expected.error().category, CoreErrorCategory::InvalidBaseline);
            CHECK_EQ(expected.error().code, CoreErrorCode::BaselineRejected);
            const auto result = run(request);
            REQUIRE_FALSE(result.has_value());
            CHECK_EQ(result.error(), expected.error());
        }

        SUBCASE("invalid search parameters fail without a result") {
            RunRequest budget = complete_run_request();
            budget.params.evaluation_budget = 0;
            RunRequest top_k = complete_run_request();
            top_k.params.top_k = 0;
            RunRequest penalty = complete_run_request();
            penalty.params.flaw_penalty = -1.0;
            RunRequest time_limit = complete_run_request();
            time_limit.params.time_limit_ms = 0;
            const std::array<RunRequest, 4> invalid_requests{
                budget,
                top_k,
                penalty,
                time_limit,
            };
            for (const RunRequest& request : invalid_requests) {
                const auto expected = validate_search_params(request.params);
                REQUIRE_FALSE(expected.has_value());
                const auto result = run(request);
                REQUIRE_FALSE(result.has_value());
                CHECK_EQ(result.error(), expected.error());
                CHECK_EQ(result.error().category, CoreErrorCategory::InvalidSearchParams);
            }
        }

        SUBCASE("a missing injected clock is an internal failure, not a partial success") {
            RunRequest request = complete_run_request();
            request.params.time_limit_ms = 10;
            const auto result = run(request);
            REQUIRE_FALSE(result.has_value());
            CHECK_EQ(result.error().category, CoreErrorCategory::InternalError);
            CHECK_EQ(result.error().code, CoreErrorCode::MonotonicClockMissing);
            CHECK_EQ(result.error().context.field_path, "hooks.monotonic_clock_ms");
        }
    }

    TEST_CASE("repeated runs preserve semantic fields, ranks, counts, and archive correspondence") {
        const RunRequest request = complete_run_request();
        auto first = run(request);
        auto second = run(request);
        REQUIRE(first.has_value());
        REQUIRE(second.has_value());

        CHECK(first.value() == second.value());
        CHECK_EQ(first->params().seed, second->params().seed);
        CHECK_EQ(first->params().evaluation_budget, second->params().evaluation_budget);
        CHECK_EQ(first->params().top_k, second->params().top_k);
        CHECK_EQ(first->params().flaw_penalty, second->params().flaw_penalty);
        CHECK_EQ(first->params().time_limit_ms, second->params().time_limit_ms);
        CHECK_EQ(first->calibration(), second->calibration());
        CHECK_EQ(first->baseline(), second->baseline());
        CHECK_EQ(first->baseline().rank, second->baseline().rank);
        CHECK_EQ(first->ranked_candidates(), second->ranked_candidates());
        CHECK_EQ(first->search(), second->search());
        CHECK(first->stats().same_semantics(second->stats()));
        CHECK_EQ(
            first->stats().calibration_evaluations,
            second->stats().calibration_evaluations
        );
        CHECK_EQ(first->stats().search_evaluations, second->stats().search_evaluations);
        CHECK_GT(first->stats().calibration_evaluations, 0uz);
        CHECK_GT(first->stats().search_evaluations, 0uz);

        for (const fp duration : {
                 first->stats().validation_problem_ms,
                 first->stats().calibration_ms,
                 first->stats().baseline_ms,
                 first->stats().search_ms,
                 first->stats().ranking_finalization_ms,
                 first->stats().total_ms,
             }) {
            CHECK(std::isfinite(duration));
            CHECK_GE(duration, 0.0);
        }

        RunStats changed = first->stats();
        changed.total_ms += 1.0;
        CHECK_FALSE(changed == first->stats());
        CHECK(changed.same_semantics(first->stats()));

        const auto problem = build_problem(request.features, request.config);
        REQUIRE(problem.has_value());
        const auto calibration = calibrate(*problem);
        REQUIRE(calibration.has_value());
        const auto direct_first = search(*problem, *calibration, request.params);
        const auto direct_second = search(*problem, *calibration, request.params);
        REQUIRE(direct_first.has_value());
        REQUIRE(direct_second.has_value());
        CHECK_EQ(direct_first->archive, direct_second->archive);
        CHECK_EQ(direct_first->summary, direct_second->summary);

        auto expected_baseline = evaluate_baseline(*problem, *calibration);
        REQUIRE(expected_baseline.has_value());
        CHECK_EQ(
            first->ranked_candidates(),
            rank_feasible(direct_first->feasible_top_k, &*expected_baseline)
        );
        CHECK_EQ(first->baseline(), *expected_baseline);
        CHECK_EQ(first->search(), direct_first->summary);
        CHECK_EQ(first->calibration(), *calibration);
    }

    TEST_CASE("run leaves every raw request input unchanged") {
        RunRequest request = complete_run_request();
        const BilingualFeatures features_before = request.features;
        const ConfigDraft config_before = request.config;
        const SearchParams params_before = request.params;
        auto result = run(request);
        REQUIRE(result.has_value());
        CHECK(same_features(request.features, features_before));
        CHECK(same_config_draft(request.config, config_before));
        CHECK(same_search_params(request.params, params_before));

        request.config.engine.population_size = 0;
        request.params.evaluation_budget = 0;
        const ConfigDraft invalid_config_before = request.config;
        const SearchParams invalid_params_before = request.params;
        auto failed = run(request);
        REQUIRE_FALSE(failed.has_value());
        CHECK(same_features(request.features, features_before));
        CHECK(same_config_draft(request.config, invalid_config_before));
        CHECK(same_search_params(request.params, invalid_params_before));
    }

    TEST_CASE("run result exposes validated data only through read-only accessors") {
        static_assert(not std::is_default_constructible_v<RunResult>);
        static_assert(not std::is_aggregate_v<RunResult>);
        static_assert(std::is_copy_constructible_v<RunResult>);
        static_assert(std::is_move_constructible_v<RunResult>);
        static_assert(std::is_same_v<
                      decltype(std::declval<RunResult&>().config()),
                      const Config&>);
        static_assert(std::is_same_v<
                      decltype(std::declval<RunResult&>().params()),
                      const SearchParams&>);
        static_assert(std::is_same_v<
                      decltype(std::declval<RunResult&>().calibration()),
                      const Calibration&>);
        static_assert(std::is_same_v<
                      decltype(std::declval<RunResult&>().baseline()),
                      const BaselineResult&>);
        static_assert(std::is_same_v<
                      decltype(std::declval<RunResult&>().ranked_candidates()),
                      const std::vector<RankedCandidate>&>);
        static_assert(std::is_same_v<
                      decltype(std::declval<RunResult&>().search()),
                      const SearchSummary&>);
        static_assert(std::is_same_v<
                      decltype(std::declval<RunResult&>().stats()),
                      const RunStats&>);
    }

}
