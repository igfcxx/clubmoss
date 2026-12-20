#include "core/run.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <set>
#include <utility>
#include <vector>

#include "core/calibration.hpp"
#include "core/config.hpp"
#include "core/errors.hpp"
#include "core/evaluation.hpp"
#include "core/layout.hpp"
#include "core/problem.hpp"
#include "core/ranking.hpp"
#include "core/search.hpp"
#include "core/types.hpp"

namespace clubmoss {

namespace {

using RunClock = std::chrono::steady_clock;

auto elapsed_ms(const RunClock::time_point start, const RunClock::time_point end) noexcept -> fp {
    const fp value =
        std::chrono::duration_cast<std::chrono::duration<fp, std::milli>>(end - start).count();
    return value < 0.0 ? 0.0 : value;
}

auto same_zones(const LayoutPlan& left, const LayoutPlan& right) -> bool {
    const auto& left_zones = left.zones();
    const auto& right_zones = right.zones();
    if (left_zones.size() != right_zones.size()) {
        return false;
    }
    for (uz index = 0; index < left_zones.size(); ++index) {
        if (left_zones[index].positions != right_zones[index].positions
            or left_zones[index].values != right_zones[index].values) {
            return false;
        }
    }
    return true;
}

auto same_config(const Config& left, const Config& right) -> bool {
    if (not std::ranges::equal(left.layout().fixed_keys(), right.layout().fixed_keys())
        or not same_zones(left.layout(), right.layout())) {
        return false;
    }

    const MetricParameters& left_metric = left.metric();
    const MetricParameters& right_metric = right.metric();
    if (left_metric.key_costs() != right_metric.key_costs()
        or left_metric.coordinates() != right_metric.coordinates()
        or left_metric.fingers() != right_metric.fingers()
        or left_metric.finger_bases() != right_metric.finger_bases()
        or left_metric.pain_levels() != right_metric.pain_levels()
        or left_metric.pain_costs() != right_metric.pain_costs()) {
        return false;
    }

    const VetoLimits& left_limits = left.limits();
    const VetoLimits& right_limits = right.limits();
    if (left_limits.finger_use_limits() != right_limits.finger_use_limits()
        or left_limits.finger_mov_limits() != right_limits.finger_mov_limits()
        or left_limits.hand_use_imbalance_limit() != right_limits.hand_use_imbalance_limit()
        or left_limits.hand_mov_imbalance_limit() != right_limits.hand_mov_imbalance_limit()
        or left_limits.allowed_pain_level() != right_limits.allowed_pain_level()
        or left_limits.top_k_ngrams() != right_limits.top_k_ngrams()) {
        return false;
    }

    if (left.weights().weights() != right.weights().weights()) {
        return false;
    }

    const EngineConfig& left_engine = left.engine();
    const EngineConfig& right_engine = right.engine();
    return left_engine.population_size() == right_engine.population_size()
           and left_engine.max_epochs() == right_engine.max_epochs()
           and left_engine.epoch_stagnation_limit() == right_engine.epoch_stagnation_limit()
           and left_engine.max_restarts() == right_engine.max_restarts();
}

auto same_params(const SearchParams& left, const SearchParams& right) -> bool {
    return left.seed == right.seed
           and left.evaluation_budget == right.evaluation_budget
           and left.top_k == right.top_k
           and left.flaw_penalty == right.flaw_penalty
           and left.time_limit_ms == right.time_limit_ms;
}

} // anonymous namespace

namespace detail {

struct RunResultAccess {
    static auto make(
        Config config,
        SearchParams params,
        Calibration calibration,
        BaselineResult baseline,
        std::vector<RankedCandidate> ranked_candidates,
        SearchSummary search,
        RunStats stats
    ) noexcept -> RunResult {
        return RunResult{
            std::move(config),
            params,
            std::move(calibration),
            std::move(baseline),
            std::move(ranked_candidates),
            search,
            stats,
        };
    }
};

} // namespace detail

RunResult::RunResult(
    Config config,
    SearchParams params,
    Calibration calibration,
    BaselineResult baseline,
    std::vector<RankedCandidate> ranked_candidates,
    SearchSummary search,
    RunStats stats
) noexcept
    : config_{std::move(config)},
      params_{params},
      calibration_{std::move(calibration)},
      baseline_{std::move(baseline)},
      ranked_candidates_{std::move(ranked_candidates)},
      search_{search},
      stats_{stats} {}

auto RunResult::operator==(const RunResult& other) const -> bool {
    return same_config(config_, other.config_)
           and same_params(params_, other.params_)
           and calibration_ == other.calibration_
           and baseline_ == other.baseline_
           and ranked_candidates_ == other.ranked_candidates_
           and search_ == other.search_
           and stats_.same_semantics(other.stats_);
}

auto run(
    const RunRequest& request,
    const RunHooks& hooks
) -> std::expected<RunResult, CoreError> {
    const RunClock::time_point run_start = RunClock::now();

    auto problem = build_problem(request.features, request.config);
    if (not problem.has_value()) {
        return std::unexpected(std::move(problem.error()));
    }
    if (auto valid = validate_search_params(request.params); not valid.has_value()) {
        return std::unexpected(std::move(valid.error()));
    }
    const RunClock::time_point validation_end = RunClock::now();

    auto calibration = calibrate(*problem);
    if (not calibration.has_value()) {
        return std::unexpected(std::move(calibration.error()));
    }
    const RunClock::time_point calibration_end = RunClock::now();

    auto baseline = evaluate_baseline(*problem, *calibration);
    if (not baseline.has_value()) {
        return std::unexpected(std::move(baseline.error()));
    }
    const RunClock::time_point baseline_end = RunClock::now();

    auto outcome = search(*problem, *calibration, request.params, hooks);
    if (not outcome.has_value()) {
        return std::unexpected(std::move(outcome.error()));
    }
    const RunClock::time_point search_end = RunClock::now();

    std::vector<EvaluatedCandidate> candidates;
    candidates.reserve(outcome->feasible_top_k.size());
    std::set<std::array<char, KEY_COUNT>> seen_layouts;
    for (const EvaluatedCandidate& candidate : outcome->feasible_top_k) {
        if (not candidate.evaluation.feasible) {
            continue;
        }
        if (not seen_layouts.insert(candidate.layout.raw_values()).second) {
            continue;
        }
        candidates.push_back(candidate);
    }
    auto ranked_candidates = rank_feasible(std::move(candidates), &*baseline);
    const RunClock::time_point finalization_end = RunClock::now();

    const RunStats stats{
        .calibration_evaluations = calibration->evaluations_used,
        .search_evaluations = outcome->summary.evaluations_used,
        .validation_problem_ms = elapsed_ms(run_start, validation_end),
        .calibration_ms = elapsed_ms(validation_end, calibration_end),
        .baseline_ms = elapsed_ms(calibration_end, baseline_end),
        .search_ms = elapsed_ms(baseline_end, search_end),
        .ranking_finalization_ms = elapsed_ms(search_end, finalization_end),
        .total_ms = elapsed_ms(run_start, finalization_end),
    };

    return detail::RunResultAccess::make(
        problem->config(),
        request.params,
        std::move(*calibration),
        std::move(*baseline),
        std::move(ranked_candidates),
        outcome->summary,
        stats
    );
}

} // namespace clubmoss
