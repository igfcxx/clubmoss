#include <doctest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

#include "_test_search_helpers.hpp"
#include "core/calibration.hpp"
#include "core/config.hpp"
#include "core/errors.hpp"
#include "core/problem.hpp"
#include "core/search.hpp"
#include "core/types.hpp"

namespace {

using namespace clubmoss;
using namespace clubmoss::testing;

auto control_config(
    const std::vector<std::vector<uz>>& zone_positions,
    const uz population_size,
    const uz max_epochs,
    const uz epoch_stagnation_limit,
    const uz max_restarts
) -> ConfigDraft {
    ConfigDraft config = evaluation_config();
    config.layout = qwerty_layout_with_zones(zone_positions);
    config.engine = EngineConfigDraft{
        .population_size = static_cast<std::int64_t>(population_size),
        .max_epochs = static_cast<std::int64_t>(max_epochs),
        .epoch_stagnation_limit = static_cast<std::int64_t>(epoch_stagnation_limit),
        .max_restarts = static_cast<std::int64_t>(max_restarts),
    };
    return config;
}

/// Two top-row zones contain only zero-frequency keys, so every layout has the same search loss
/// while the 14,400-layout space cannot be exhausted by the short control fixtures.
auto wide_config(
    const uz population_size,
    const uz max_epochs,
    const uz epoch_stagnation_limit,
    const uz max_restarts
) -> ConfigDraft {
    return control_config(
        {{0, 1, 2, 3, 4}, {5, 6, 7, 8, 9}},
        population_size,
        max_epochs,
        epoch_stagnation_limit,
        max_restarts
    );
}

/// One zone mixes position 10 (the hand-calculated fixture's A key) with zero-frequency keys, so
/// the 720 layouts have different search losses and strict archive improvements are observable.
auto mixed_config(
    const uz population_size,
    const uz max_epochs,
    const uz epoch_stagnation_limit,
    const uz max_restarts
) -> ConfigDraft {
    return control_config(
        {{0, 1, 2, 3, 4, 10}},
        population_size,
        max_epochs,
        epoch_stagnation_limit,
        max_restarts
    );
}

/// A four-key zone permutes A, B and C (with their distinct frequencies and geometry) plus one
/// zero-frequency key, giving a 24-layout space with many distinct search losses.
auto varied_config(
    const uz population_size,
    const uz max_epochs,
    const uz epoch_stagnation_limit,
    const uz max_restarts
) -> ConfigDraft {
    return control_config(
        {{0, 10, 22, 24}},
        population_size,
        max_epochs,
        epoch_stagnation_limit,
        max_restarts
    );
}

struct SteppingClock {
    fp current{};
    fp step{};
    uz calls{};

    auto hook() -> std::function<fp()> {
        return [this]() -> fp {
            const fp reading = current;
            current += step;
            ++calls;
            return reading;
        };
    }
};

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

struct OneShotCancel {
    uz trigger_call{};
    uz calls{};

    auto hook() -> std::function<bool()> {
        return [this]() -> bool {
            ++calls;
            return calls == trigger_call;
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

struct EpochSequence {
    std::optional<fp> initial_best;
    std::vector<std::optional<fp>> epoch_bests;
};

auto collect_epochs(const std::vector<ProgressSnapshot>& snapshots) -> EpochSequence {
    EpochSequence sequence;
    bool captured_initial = false;
    uz epochs_seen = 0;
    for (const ProgressSnapshot& snapshot : snapshots) {
        if (snapshot.phase != RunPhase::Search or snapshot.reserved != 0) {
            continue;
        }
        if (not captured_initial and snapshot.completed > 0 and snapshot.epochs == 0
            and snapshot.restarts == 0) {
            sequence.initial_best = snapshot.best_loss;
            captured_initial = true;
        }
        while (epochs_seen < snapshot.epochs) {
            sequence.epoch_bests.push_back(snapshot.best_loss);
            ++epochs_seen;
        }
    }
    return sequence;
}

auto check_outcome_accounting(
    const Problem& problem,
    const Calibration& calibration,
    const SearchParams& params,
    const SearchOutcome& outcome
) -> void {
    const SearchSummary& summary = outcome.summary;
    CHECK_LE(summary.evaluations_used, params.evaluation_budget);
    CHECK_EQ(summary.archive_stats.inserted_count, outcome.archive.size());
    CHECK_EQ(
        summary.archive_stats.inserted_count + summary.archive_stats.duplicate_count,
        summary.evaluations_used
    );
    CHECK_EQ(summary.archive_stats.evicted_count, 0uz);
    CHECK_FALSE(summary.archive_stats.truncated);
    CHECK_EQ(outcome.feasible_top_k, expected_top_k(outcome, params.top_k));
    for (const EvaluatedCandidate& candidate : outcome.feasible_top_k) {
        CHECK(candidate.evaluation.feasible);
    }
    if (outcome.archive.empty()) {
        CHECK_FALSE(summary.best_loss.has_value());
    } else {
        REQUIRE(summary.best_loss.has_value());
        CHECK_EQ(
            *summary.best_loss,
            doctest::Approx(expected_best_loss(outcome.archive, params.flaw_penalty))
        );
    }
    check_archive_matches_direct_evaluation(problem, calibration, outcome.archive);
}

} // anonymous namespace

TEST_SUITE("search-controls") {

    TEST_CASE("search reports exhaustion before spending leftover budget on known layouts") {
        {
            const Problem problem = problem_for(evaluation_features(), two_layout_config());
            const Calibration calibration = evaluation_calibration(problem);
            const SearchParams params = make_search_params(16);
            const SearchOutcome outcome = require_search(problem, calibration, params);

            CHECK(outcome.summary.stop_reason == StopReason::SearchSpaceExhausted);
            CHECK_EQ(outcome.summary.evaluations_used, 2uz);
            CHECK_EQ(outcome.summary.epochs, 0uz);
            CHECK_EQ(outcome.summary.restarts, 0uz);
            CHECK_EQ(outcome.archive.size(), 2uz);
            CHECK_EQ(outcome.summary.archive_stats.inserted_count, 2uz);
            CHECK_EQ(outcome.summary.archive_stats.duplicate_count, 0uz);
            check_outcome_accounting(problem, calibration, params, outcome);
        }

        {
            const Problem problem = problem_for(evaluation_features(), six_layout_config());
            const Calibration calibration = evaluation_calibration(problem);
            const SearchParams params = make_search_params(12, 3);
            const SearchOutcome outcome = require_search(problem, calibration, params);

            CHECK(outcome.summary.stop_reason == StopReason::SearchSpaceExhausted);
            CHECK_EQ(outcome.summary.evaluations_used, 6uz);
            CHECK_EQ(outcome.summary.epochs, 0uz);
            CHECK_EQ(outcome.summary.restarts, 0uz);
            CHECK_EQ(outcome.archive.size(), 6uz);
            CHECK_EQ(outcome.summary.archive_stats.inserted_count, 6uz);
            CHECK_EQ(outcome.summary.archive_stats.duplicate_count, 0uz);
            check_outcome_accounting(problem, calibration, params, outcome);
        }

        const Problem zero_zone = problem_for(evaluation_features(), zero_zone_config());
        const Calibration zero_calibration = evaluation_calibration(zero_zone);
        {
            const SearchParams params = make_search_params(1);
            const SearchOutcome outcome = require_search(zero_zone, zero_calibration, params);

            CHECK(outcome.summary.stop_reason == StopReason::BudgetExhausted);
            CHECK_EQ(outcome.summary.evaluations_used, 1uz);
            CHECK_EQ(outcome.summary.epochs, 0uz);
            CHECK_EQ(outcome.archive.size(), 1uz);
            check_outcome_accounting(zero_zone, zero_calibration, params, outcome);
        }
        {
            const SearchParams params = make_search_params(5);
            const SearchOutcome outcome = require_search(zero_zone, zero_calibration, params);

            CHECK(outcome.summary.stop_reason == StopReason::SearchSpaceExhausted);
            CHECK_EQ(outcome.summary.evaluations_used, 1uz);
            CHECK_EQ(outcome.summary.epochs, 0uz);
            CHECK_EQ(outcome.archive.size(), 1uz);
            check_outcome_accounting(zero_zone, zero_calibration, params, outcome);
        }
    }

    TEST_CASE("space exhaustion stops before another evaluation while budget remains") {
        const Problem problem = problem_for(evaluation_features(), varied_config(3, 1000, 1000, 0));
        const Calibration calibration = evaluation_calibration(problem);

        for (const uz budget : {60uz, 61uz, 62uz, 63uz, 64uz, 65uz}) {
            CAPTURE(budget);
            const SearchParams params = make_search_params(budget, 3, 2);
            const SearchOutcome outcome = require_search(problem, calibration, params);

            CHECK(outcome.summary.stop_reason == StopReason::SearchSpaceExhausted);
            CHECK_EQ(outcome.summary.evaluations_used, 59uz);
            CHECK_EQ(outcome.summary.epochs, 18uz);
            CHECK_EQ(outcome.summary.restarts, 0uz);
            REQUIRE_EQ(outcome.archive.size(), 24uz);
            CHECK_EQ(outcome.summary.archive_stats.inserted_count, 24uz);
            check_outcome_accounting(problem, calibration, params, outcome);
        }

        {
            ProgressLog progress;
            RunHooks hooks;
            hooks.progress = progress.hook();
            const SearchParams params = make_search_params(60, 3, 2);
            const SearchOutcome outcome = require_search(problem, calibration, params, hooks);

            REQUIRE(progress.snapshots.size() >= 2);
            const ProgressSnapshot& last = progress.snapshots.back();
            CHECK_EQ(last.completed, 59uz);
            CHECK_EQ(last.reserved, 0uz);
            CHECK_EQ(last.epochs, 18uz);
            CHECK_EQ(last.budget_total, 60uz);
            CHECK(progress.snapshots[progress.snapshots.size() - 2] == last);
            check_outcome_accounting(problem, calibration, params, outcome);
        }

        {
            const SearchParams params = make_search_params(59, 3, 2);
            const SearchOutcome outcome = require_search(problem, calibration, params);

            CHECK(outcome.summary.stop_reason == StopReason::BudgetExhausted);
            CHECK_EQ(outcome.summary.evaluations_used, 59uz);
            CHECK_EQ(outcome.summary.epochs, 18uz);
            REQUIRE_EQ(outcome.archive.size(), 24uz);
            check_outcome_accounting(problem, calibration, params, outcome);
        }
    }

    TEST_CASE("epoch stagnation and epoch caps stop deterministic runs") {
        const Problem problem = problem_for(evaluation_features(), wide_config(2, 10, 2, 0));
        const Calibration calibration = evaluation_calibration(problem);
        {
            const SearchParams params = make_search_params(1000);
            const SearchOutcome outcome = require_search(problem, calibration, params);

            CHECK(outcome.summary.stop_reason == StopReason::EpochStagnation);
            CHECK_EQ(outcome.summary.evaluations_used, 6uz);
            CHECK_EQ(outcome.summary.epochs, 2uz);
            CHECK_EQ(outcome.summary.restarts, 0uz);
            CHECK_LT(outcome.summary.evaluations_used, params.evaluation_budget);
            check_outcome_accounting(problem, calibration, params, outcome);
        }

        {
            const Problem limit_one = problem_for(evaluation_features(), wide_config(2, 10, 1, 0));
            const Calibration limit_one_calibration = evaluation_calibration(limit_one);
            const SearchParams params = make_search_params(1000);
            const SearchOutcome outcome = require_search(limit_one, limit_one_calibration, params);

            CHECK(outcome.summary.stop_reason == StopReason::EpochStagnation);
            CHECK_EQ(outcome.summary.evaluations_used, 4uz);
            CHECK_EQ(outcome.summary.epochs, 1uz);
            CHECK_EQ(outcome.summary.restarts, 0uz);
            check_outcome_accounting(limit_one, limit_one_calibration, params, outcome);
        }

        {
            const Problem capped = problem_for(evaluation_features(), wide_config(2, 3, 10, 0));
            const Calibration capped_calibration = evaluation_calibration(capped);
            const SearchParams params = make_search_params(1000);
            const SearchOutcome outcome = require_search(capped, capped_calibration, params);

            CHECK(outcome.summary.stop_reason == StopReason::EpochStagnation);
            CHECK_EQ(outcome.summary.evaluations_used, 8uz);
            CHECK_EQ(outcome.summary.epochs, 3uz);
            CHECK_EQ(outcome.summary.restarts, 0uz);
            check_outcome_accounting(capped, capped_calibration, params, outcome);
        }
    }

    TEST_CASE("restarts begin fresh runs on the continuing rng stream with a persistent archive") {
        const SearchParams params = make_search_params(1000);
        const Problem prefix_problem = problem_for(evaluation_features(), wide_config(2, 2, 10, 0));
        const Calibration prefix_calibration = evaluation_calibration(prefix_problem);
        const SearchOutcome prefix = require_search(prefix_problem, prefix_calibration, params);

        CHECK(prefix.summary.stop_reason == StopReason::EpochStagnation);
        CHECK_EQ(prefix.summary.evaluations_used, 6uz);
        CHECK_EQ(prefix.summary.epochs, 2uz);
        CHECK_EQ(prefix.summary.restarts, 0uz);
        check_outcome_accounting(prefix_problem, prefix_calibration, params, prefix);

        const Problem restarted_problem = problem_for(evaluation_features(), wide_config(2, 2, 10, 2));
        const Calibration restarted_calibration = evaluation_calibration(restarted_problem);
        const SearchOutcome restarted =
            require_search(restarted_problem, restarted_calibration, params);

        CHECK(restarted.summary.stop_reason == StopReason::RestartStagnation);
        CHECK_EQ(restarted.summary.evaluations_used, 18uz);
        CHECK_EQ(restarted.summary.epochs, 6uz);
        CHECK_EQ(restarted.summary.restarts, 2uz);
        CHECK_LT(restarted.summary.evaluations_used, params.evaluation_budget);
        REQUIRE_GE(restarted.archive.size(), prefix.archive.size());
        for (uz index = 0; index < prefix.archive.size(); ++index) {
            CHECK_EQ(restarted.archive[index], prefix.archive[index]);
        }
        CHECK_GT(restarted.archive.size(), prefix.archive.size());
        check_outcome_accounting(restarted_problem, restarted_calibration, params, restarted);
    }

    TEST_CASE("zero epoch runs still terminate and honor restart and budget caps") {
        const SearchParams params = make_search_params(1000);
        {
            const Problem problem = problem_for(evaluation_features(), wide_config(2, 0, 1, 0));
            const Calibration calibration = evaluation_calibration(problem);
            const SearchOutcome outcome = require_search(problem, calibration, params);

            CHECK(outcome.summary.stop_reason == StopReason::EpochStagnation);
            CHECK_EQ(outcome.summary.evaluations_used, 2uz);
            CHECK_EQ(outcome.summary.epochs, 0uz);
            CHECK_EQ(outcome.summary.restarts, 0uz);
            check_outcome_accounting(problem, calibration, params, outcome);
        }

        {
            const Problem problem = problem_for(evaluation_features(), wide_config(2, 0, 1, 2));
            const Calibration calibration = evaluation_calibration(problem);
            const SearchOutcome outcome = require_search(problem, calibration, params);

            CHECK(outcome.summary.stop_reason == StopReason::RestartStagnation);
            CHECK_EQ(outcome.summary.evaluations_used, 6uz);
            CHECK_EQ(outcome.summary.epochs, 0uz);
            CHECK_EQ(outcome.summary.restarts, 2uz);
            check_outcome_accounting(problem, calibration, params, outcome);
        }

        {
            const Problem problem = problem_for(evaluation_features(), wide_config(2, 0, 1, 2));
            const Calibration calibration = evaluation_calibration(problem);
            const SearchParams capped = make_search_params(4);
            const SearchOutcome outcome = require_search(problem, calibration, capped);

            CHECK(outcome.summary.stop_reason == StopReason::BudgetExhausted);
            CHECK_EQ(outcome.summary.evaluations_used, 4uz);
            CHECK_EQ(outcome.summary.epochs, 0uz);
            CHECK_EQ(outcome.summary.restarts, 1uz);
            check_outcome_accounting(problem, calibration, capped, outcome);
        }
    }

    TEST_CASE("a restarted search classifies its final run by strict archive-best improvement") {
        const Problem problem = problem_for(evaluation_features(), varied_config(2, 1, 5, 1));
        const Calibration calibration = evaluation_calibration(problem);
        bool saw_epoch_stagnation = false;
        bool saw_restart_stagnation = false;

        for (std::uint64_t seed = 0; seed < 32; ++seed) {
            SearchParams params = make_search_params(100);
            params.seed = seed;
            ProgressLog progress;
            RunHooks hooks;
            hooks.progress = progress.hook();
            const SearchOutcome outcome = require_search(problem, calibration, params, hooks);
            CAPTURE(seed);

            CHECK_EQ(outcome.summary.evaluations_used, 8uz);
            CHECK_EQ(outcome.summary.epochs, 2uz);
            CHECK_EQ(outcome.summary.restarts, 1uz);
            REQUIRE(outcome.summary.best_loss.has_value());

            const ProgressSnapshot* restart_snapshot = nullptr;
            for (const ProgressSnapshot& snapshot : progress.snapshots) {
                if (snapshot.restarts == 1) {
                    restart_snapshot = &snapshot;
                    break;
                }
            }
            REQUIRE(restart_snapshot != nullptr);
            REQUIRE(restart_snapshot->best_loss.has_value());

            const bool improved = *outcome.summary.best_loss < *restart_snapshot->best_loss;
            const StopReason expected =
                improved ? StopReason::EpochStagnation : StopReason::RestartStagnation;
            CHECK(outcome.summary.stop_reason == expected);
            if (expected == StopReason::EpochStagnation) {
                saw_epoch_stagnation = true;
            } else {
                saw_restart_stagnation = true;
            }
            check_outcome_accounting(problem, calibration, params, outcome);
        }

        CHECK(saw_epoch_stagnation);
        CHECK(saw_restart_stagnation);
    }

    TEST_CASE("stagnation counters reset only on strict archive-best improvement") {
        constexpr uz MAX_EPOCHS = 100;
        constexpr uz STAGNATION_LIMIT = 2;
        const Problem problem =
            problem_for(evaluation_features(), mixed_config(1, MAX_EPOCHS, STAGNATION_LIMIT, 0));
        const Calibration calibration = evaluation_calibration(problem);
        bool found_reset = false;

        for (std::uint64_t seed = 0; seed < 64; ++seed) {
            SearchParams params = make_search_params(200);
            params.seed = seed;
            ProgressLog progress;
            RunHooks hooks;
            hooks.progress = progress.hook();
            const SearchOutcome outcome = require_search(problem, calibration, params, hooks);
            CAPTURE(seed);

            const EpochSequence sequence = collect_epochs(progress.snapshots);
            REQUIRE(sequence.initial_best.has_value());
            CHECK_EQ(sequence.epoch_bests.size(), outcome.summary.epochs);
            check_outcome_accounting(problem, calibration, params, outcome);

            std::optional<fp> reference = sequence.initial_best;
            uz consecutive = 0;
            uz expected_epochs = 0;
            bool rule_reached = false;
            bool reset_exercised = false;
            for (const std::optional<fp>& epoch_best : sequence.epoch_bests) {
                const bool improved = epoch_best.has_value()
                                      and (not reference.has_value() or *epoch_best < *reference);
                if (improved) {
                    if (consecutive > 0) {
                        reset_exercised = true;
                    }
                    reference = epoch_best;
                    consecutive = 0;
                } else {
                    ++consecutive;
                }
                ++expected_epochs;
                if (consecutive >= STAGNATION_LIMIT or expected_epochs >= MAX_EPOCHS) {
                    rule_reached = true;
                    break;
                }
            }

            if (outcome.summary.stop_reason == StopReason::EpochStagnation) {
                CHECK(rule_reached);
                CHECK_EQ(outcome.summary.epochs, expected_epochs);
                if (reset_exercised) {
                    found_reset = true;
                }
            }
        }

        CHECK(found_reset);
    }

    TEST_CASE("time limits use only the injected monotonic clock at documented checkpoints") {
        const Problem problem = problem_for(evaluation_features(), wide_config(2, 100, 100, 0));
        const Calibration calibration = evaluation_calibration(problem);
        {
            SteppingClock clock{.current = 0.0, .step = 25.0};
            SearchParams params = make_search_params(1000);
            params.time_limit_ms = 100;
            RunHooks hooks;
            hooks.monotonic_clock_ms = clock.hook();
            const SearchOutcome outcome = require_search(problem, calibration, params, hooks);

            CHECK(outcome.summary.stop_reason == StopReason::TimeLimitExceeded);
            CHECK_EQ(outcome.summary.evaluations_used, 2uz);
            CHECK_EQ(outcome.summary.epochs, 0uz);
            CHECK_EQ(outcome.summary.restarts, 0uz);
            CHECK_EQ(clock.calls, 6uz);
            CHECK_EQ(outcome.archive.size(), 2uz);
            check_outcome_accounting(problem, calibration, params, outcome);

            SteppingClock repeated_clock{.current = 0.0, .step = 25.0};
            RunHooks repeated_hooks;
            repeated_hooks.monotonic_clock_ms = repeated_clock.hook();
            const SearchOutcome repeated =
                require_search(problem, calibration, params, repeated_hooks);
            CHECK(repeated == outcome);
            CHECK_EQ(repeated_clock.calls, clock.calls);
        }

        {
            ScriptedClock clock{.readings = {0.0, 0.0, 100.0}};
            SearchParams params = make_search_params(1000);
            params.time_limit_ms = 100;
            RunHooks hooks;
            hooks.monotonic_clock_ms = clock.hook();
            const SearchOutcome outcome = require_search(problem, calibration, params, hooks);

            CHECK(outcome.summary.stop_reason == StopReason::TimeLimitExceeded);
            CHECK_EQ(outcome.summary.evaluations_used, 0uz);
            CHECK_EQ(outcome.summary.epochs, 0uz);
            CHECK_EQ(outcome.summary.restarts, 0uz);
            CHECK_EQ(clock.calls, 4uz);
            CHECK(outcome.archive.empty());
            CHECK(outcome.feasible_top_k.empty());
            CHECK_FALSE(outcome.summary.best_loss.has_value());
            check_outcome_accounting(problem, calibration, params, outcome);
        }

        {
            SteppingClock clock{.current = 0.0, .step = 25.0};
            SearchParams params = make_search_params(1000);
            params.time_limit_ms = 175;
            RunHooks hooks;
            hooks.monotonic_clock_ms = clock.hook();
            const SearchOutcome outcome = require_search(problem, calibration, params, hooks);

            CHECK(outcome.summary.stop_reason == StopReason::TimeLimitExceeded);
            CHECK_EQ(outcome.summary.evaluations_used, 4uz);
            CHECK_EQ(outcome.summary.epochs, 1uz);
            CHECK_EQ(outcome.summary.restarts, 0uz);
            CHECK_EQ(clock.calls, 9uz);
            CHECK_EQ(outcome.archive.size(), 4uz);
            check_outcome_accounting(problem, calibration, params, outcome);
        }
    }

    TEST_CASE("a missing monotonic clock hook fails with a stable internal error") {
        const Problem problem = problem_for(evaluation_features(), wide_config(2, 10, 10, 0));
        const Calibration calibration = evaluation_calibration(problem);
        const Calibration before = calibration;
        SearchParams params = make_search_params(100);
        params.time_limit_ms = 10;
        ProgressLog progress;
        RunHooks hooks;
        hooks.progress = progress.hook();

        const auto result = search(problem, calibration, params, hooks);
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error().category == CoreErrorCategory::InternalError);
        CHECK(result.error().code == CoreErrorCode::MonotonicClockMissing);
        CHECK_EQ(result.error().context.field_path, "hooks.monotonic_clock_ms");
        CHECK_EQ(to_string(result.error().code), "monotonic_clock_missing");
        CHECK(progress.snapshots.empty());
        CHECK(calibration == before);

        SearchParams invalid = params;
        invalid.time_limit_ms = 0;
        const auto invalid_result = search(problem, calibration, invalid, hooks);
        REQUIRE_FALSE(invalid_result.has_value());
        CHECK(invalid_result.error().category == CoreErrorCategory::InvalidSearchParams);
        CHECK(invalid_result.error().code == CoreErrorCode::TimeLimitNotPositive);
    }

    TEST_CASE("an absent time limit never calls the clock hook") {
        const Problem problem = problem_for(evaluation_features(), wide_config(2, 1, 1, 0));
        const Calibration calibration = evaluation_calibration(problem);
        SteppingClock clock{.current = 0.0, .step = 1000.0};
        RunHooks hooks;
        hooks.monotonic_clock_ms = clock.hook();
        const SearchParams params = make_search_params(1000);
        const SearchOutcome outcome = require_search(problem, calibration, params, hooks);

        CHECK_EQ(clock.calls, 0uz);
        CHECK(outcome.summary.stop_reason == StopReason::EpochStagnation);
        CHECK_EQ(outcome.summary.evaluations_used, 4uz);
        check_outcome_accounting(problem, calibration, params, outcome);
    }

    TEST_CASE("cancellation takes precedence over an expired time limit and stops before evaluation") {
        const Problem problem = problem_for(evaluation_features(), wide_config(2, 100, 100, 0));
        const Calibration calibration = evaluation_calibration(problem);
        SteppingClock clock{.current = 0.0, .step = 25.0};
        ScriptedCancel cancel{.trigger_call = 1};
        SearchParams params = make_search_params(1000);
        params.time_limit_ms = 100;
        RunHooks hooks;
        hooks.monotonic_clock_ms = clock.hook();
        hooks.cancel_requested = cancel.hook();
        const SearchOutcome outcome = require_search(problem, calibration, params, hooks);

        CHECK(outcome.summary.stop_reason == StopReason::Cancelled);
        CHECK_EQ(outcome.summary.evaluations_used, 0uz);
        CHECK_EQ(outcome.summary.epochs, 0uz);
        CHECK_EQ(outcome.summary.restarts, 0uz);
        CHECK_EQ(clock.calls, 1uz);
        CHECK_EQ(cancel.calls, 2uz);
        CHECK(outcome.archive.empty());
        CHECK(outcome.feasible_top_k.empty());
        CHECK_FALSE(outcome.summary.best_loss.has_value());
        check_outcome_accounting(problem, calibration, params, outcome);
    }

    TEST_CASE("control stops take precedence over budget exhaustion at the same checkpoint") {
        const Problem problem = problem_for(evaluation_features(), two_layout_config());
        const Calibration calibration = evaluation_calibration(problem);
        const SearchParams params = make_search_params(2, 3);

        {
            ScriptedClock clock{.readings = {0.0, 10.0, 20.0, 30.0, 100.0}};
            SearchParams limited = params;
            limited.time_limit_ms = 100;
            RunHooks hooks;
            hooks.monotonic_clock_ms = clock.hook();
            const SearchOutcome outcome =
                require_search(problem, calibration, limited, hooks);

            CHECK(outcome.summary.stop_reason == StopReason::TimeLimitExceeded);
            CHECK_EQ(outcome.summary.evaluations_used, 2uz);
            CHECK_EQ(outcome.summary.epochs, 0uz);
            CHECK_EQ(clock.calls, 6uz);
            check_outcome_accounting(problem, calibration, limited, outcome);
        }

        {
            ScriptedCancel cancel{.trigger_call = 4};
            RunHooks hooks;
            hooks.cancel_requested = cancel.hook();
            const SearchOutcome outcome =
                require_search(problem, calibration, params, hooks);

            CHECK(outcome.summary.stop_reason == StopReason::Cancelled);
            CHECK_EQ(outcome.summary.evaluations_used, 2uz);
            CHECK_EQ(outcome.summary.epochs, 0uz);
            CHECK_EQ(cancel.calls, 5uz);
            check_outcome_accounting(problem, calibration, params, outcome);
        }
    }

    TEST_CASE("a later budget verdict never downgrades an accepted cancellation") {
        const Problem problem = problem_for(evaluation_features(), two_layout_config());
        const Calibration calibration = evaluation_calibration(problem);
        const SearchParams params = make_search_params(2, 3);
        OneShotCancel cancel{.trigger_call = 4};
        RunHooks hooks;
        hooks.cancel_requested = cancel.hook();
        const SearchOutcome outcome = require_search(problem, calibration, params, hooks);

        CHECK(outcome.summary.stop_reason == StopReason::Cancelled);
        CHECK_EQ(outcome.summary.evaluations_used, 2uz);
        CHECK_EQ(outcome.summary.epochs, 0uz);
        CHECK_EQ(outcome.summary.restarts, 0uz);
        CHECK_EQ(cancel.calls, 5uz);
        CHECK_EQ(outcome.archive.size(), 2uz);
        check_outcome_accounting(problem, calibration, params, outcome);
    }

    TEST_CASE("cancellation at a child checkpoint returns the archive through the prior evaluations") {
        const Problem problem = problem_for(evaluation_features(), wide_config(2, 100, 100, 0));
        const Calibration calibration = evaluation_calibration(problem);
        ScriptedCancel cancel{.trigger_call = 5};
        ProgressLog progress;
        RunHooks hooks;
        hooks.cancel_requested = cancel.hook();
        hooks.progress = progress.hook();
        const SearchParams params = make_search_params(1000);
        const SearchOutcome outcome = require_search(problem, calibration, params, hooks);

        CHECK(outcome.summary.stop_reason == StopReason::Cancelled);
        CHECK_EQ(outcome.summary.evaluations_used, 2uz);
        CHECK_EQ(outcome.summary.epochs, 0uz);
        CHECK_EQ(outcome.summary.restarts, 0uz);
        CHECK_EQ(cancel.calls, 6uz);
        CHECK_EQ(outcome.archive.size(), 2uz);
        REQUIRE_EQ(progress.snapshots.size(), 5uz);
        CHECK_EQ(progress.snapshots[0].completed, 0uz);
        CHECK_EQ(progress.snapshots[0].reserved, 0uz);
        CHECK_EQ(progress.snapshots[1].completed, 2uz);
        CHECK_EQ(progress.snapshots[1].reserved, 0uz);
        CHECK_EQ(progress.snapshots[2].completed, 2uz);
        CHECK_EQ(progress.snapshots[2].reserved, 2uz);
        CHECK_EQ(progress.snapshots[3].completed, 2uz);
        CHECK_EQ(progress.snapshots[3].reserved, 0uz);
        CHECK_EQ(progress.snapshots[4].completed, 2uz);
        CHECK_EQ(progress.snapshots[4].reserved, 0uz);
        check_outcome_accounting(problem, calibration, params, outcome);

        ScriptedCancel repeated_cancel{.trigger_call = 5};
        RunHooks repeated_hooks;
        repeated_hooks.cancel_requested = repeated_cancel.hook();
        const SearchOutcome repeated =
            require_search(problem, calibration, params, repeated_hooks);
        CHECK(repeated == outcome);
        CHECK_EQ(repeated_cancel.calls, cancel.calls);
    }

    TEST_CASE("cancellation at an epoch boundary keeps the completed epoch and its archive") {
        const Problem problem = problem_for(evaluation_features(), wide_config(2, 100, 100, 0));
        const Calibration calibration = evaluation_calibration(problem);
        ScriptedCancel cancel{.trigger_call = 7};
        RunHooks hooks;
        hooks.cancel_requested = cancel.hook();
        const SearchParams params = make_search_params(1000, 3);
        const SearchOutcome outcome = require_search(problem, calibration, params, hooks);

        CHECK(outcome.summary.stop_reason == StopReason::Cancelled);
        CHECK_EQ(outcome.summary.evaluations_used, 4uz);
        CHECK_EQ(outcome.summary.epochs, 1uz);
        CHECK_EQ(outcome.summary.restarts, 0uz);
        CHECK_EQ(cancel.calls, 8uz);
        CHECK_EQ(outcome.archive.size(), 4uz);
        check_outcome_accounting(problem, calibration, params, outcome);
    }

    TEST_CASE("progress notifications follow documented checkpoints and never alter outcomes") {
        const Problem problem = problem_for(evaluation_features(), wide_config(2, 1, 1, 1));
        const Calibration calibration = evaluation_calibration(problem);
        const SearchParams params = make_search_params(1000);
        const SearchOutcome baseline = require_search(problem, calibration, params);
        CHECK(baseline.summary.stop_reason == StopReason::RestartStagnation);
        CHECK_EQ(baseline.summary.evaluations_used, 8uz);
        CHECK_EQ(baseline.summary.epochs, 2uz);
        CHECK_EQ(baseline.summary.restarts, 1uz);
        REQUIRE(baseline.summary.best_loss.has_value());

        ProgressLog progress;
        RunHooks hooks;
        hooks.progress = progress.hook();
        const SearchOutcome observed = require_search(problem, calibration, params, hooks);
        CHECK(observed == baseline);
        check_outcome_accounting(problem, calibration, params, observed);

        struct ExpectedFields {
            uz completed;
            uz reserved;
            uz epochs;
            uz restarts;
        };
        const std::array<ExpectedFields, 9> expected{{
            {.completed = 0, .reserved = 0, .epochs = 0, .restarts = 0},
            {.completed = 2, .reserved = 0, .epochs = 0, .restarts = 0},
            {.completed = 2, .reserved = 2, .epochs = 0, .restarts = 0},
            {.completed = 4, .reserved = 0, .epochs = 1, .restarts = 0},
            {.completed = 4, .reserved = 0, .epochs = 1, .restarts = 1},
            {.completed = 6, .reserved = 0, .epochs = 1, .restarts = 1},
            {.completed = 6, .reserved = 2, .epochs = 1, .restarts = 1},
            {.completed = 8, .reserved = 0, .epochs = 2, .restarts = 1},
            {.completed = 8, .reserved = 0, .epochs = 2, .restarts = 1},
        }};
        REQUIRE_EQ(progress.snapshots.size(), expected.size());
        for (uz index = 0; index < expected.size(); ++index) {
            CAPTURE(index);
            const ProgressSnapshot& snapshot = progress.snapshots[index];
            CHECK(snapshot.phase == RunPhase::Search);
            CHECK_EQ(snapshot.completed, expected[index].completed);
            CHECK_EQ(snapshot.reserved, expected[index].reserved);
            CHECK_EQ(snapshot.epochs, expected[index].epochs);
            CHECK_EQ(snapshot.restarts, expected[index].restarts);
            CHECK_EQ(snapshot.budget_total, params.evaluation_budget);
            if (index == 0) {
                CHECK_FALSE(snapshot.best_loss.has_value());
            } else {
                REQUIRE(snapshot.best_loss.has_value());
                CHECK_EQ(*snapshot.best_loss, doctest::Approx(*baseline.summary.best_loss));
            }
        }

        ProgressLog noisy;
        RunHooks noisy_hooks;
        noisy_hooks.progress = [&noisy](const ProgressSnapshot& snapshot) {
            ProgressSnapshot copy = snapshot;
            copy.completed = 999;
            copy.reserved = 123;
            copy.best_loss = 0.0;
            noisy.snapshots.push_back(copy);
        };
        const SearchOutcome mutated_copy = require_search(problem, calibration, params, noisy_hooks);
        CHECK(mutated_copy == baseline);
        CHECK_EQ(noisy.snapshots.size(), expected.size());
    }

    TEST_CASE("progress snapshots report the reserved size of a partial funded batch") {
        const Problem problem = problem_for(evaluation_features(), evaluation_config());
        const Calibration calibration = evaluation_calibration(problem);
        const SearchParams params = make_search_params(17);
        ProgressLog progress;
        RunHooks hooks;
        hooks.progress = progress.hook();
        const SearchOutcome outcome = require_search(problem, calibration, params, hooks);

        CHECK(outcome.summary.stop_reason == StopReason::BudgetExhausted);
        CHECK_EQ(outcome.summary.evaluations_used, 17uz);
        CHECK_EQ(outcome.summary.epochs, 0uz);
        CHECK_EQ(outcome.summary.restarts, 0uz);
        REQUIRE_EQ(progress.snapshots.size(), 5uz);
        CHECK_EQ(progress.snapshots[0].completed, 0uz);
        CHECK_EQ(progress.snapshots[0].reserved, 0uz);
        CHECK_EQ(progress.snapshots[1].completed, 16uz);
        CHECK_EQ(progress.snapshots[1].reserved, 0uz);
        CHECK_EQ(progress.snapshots[2].completed, 16uz);
        CHECK_EQ(progress.snapshots[2].reserved, 1uz);
        CHECK_EQ(progress.snapshots[3].completed, 17uz);
        CHECK_EQ(progress.snapshots[3].reserved, 0uz);
        CHECK_EQ(progress.snapshots[3].epochs, 0uz);
        CHECK_EQ(progress.snapshots[4].completed, 17uz);
        CHECK_EQ(progress.snapshots[4].reserved, 0uz);
        for (const ProgressSnapshot& snapshot : progress.snapshots) {
            CHECK(snapshot.phase == RunPhase::Search);
            CHECK_EQ(snapshot.budget_total, params.evaluation_budget);
            CHECK_LE(snapshot.completed + snapshot.reserved, params.evaluation_budget);
        }
        check_outcome_accounting(problem, calibration, params, outcome);
    }

    TEST_CASE("hooks leave the frozen calibration untouched and fixed control decisions repeat") {
        const Problem problem = problem_for(evaluation_features(), wide_config(2, 100, 100, 0));
        const Calibration calibration = evaluation_calibration(problem);
        const Calibration frozen = calibration;
        SearchParams params = make_search_params(100, 3, 0, 0.25);
        params.time_limit_ms = 1000000;

        const auto run_with_hooks = [&]() -> SearchOutcome {
            SteppingClock clock{.current = 100.0, .step = 1.0};
            ScriptedCancel cancel{.trigger_call = 0};
            ProgressLog progress;
            RunHooks hooks;
            hooks.monotonic_clock_ms = clock.hook();
            hooks.cancel_requested = cancel.hook();
            hooks.progress = progress.hook();
            const SearchOutcome outcome = require_search(problem, calibration, params, hooks);
            CHECK(calibration == frozen);
            CHECK_GT(cancel.calls, 0uz);
            CHECK_GT(progress.snapshots.size(), 0uz);
            return outcome;
        };

        const SearchOutcome first = run_with_hooks();
        const SearchOutcome second = run_with_hooks();
        CHECK(first == second);
        CHECK(calibration == frozen);
        CHECK_EQ(calibration.evaluations_used, frozen.evaluations_used);

        SearchParams baseline_params = params;
        baseline_params.time_limit_ms = std::nullopt;
        const SearchOutcome baseline = require_search(problem, calibration, baseline_params);
        CHECK(first == baseline);
        CHECK(first.summary.stop_reason == StopReason::BudgetExhausted);
        CHECK_EQ(first.summary.evaluations_used, 100uz);
        check_outcome_accounting(problem, calibration, params, first);
    }

}
