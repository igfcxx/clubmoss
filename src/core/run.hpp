#pragma once

#include <expected>
#include <vector>

#include "core/calibration.hpp"
#include "core/config.hpp"
#include "core/corpus.hpp"
#include "core/errors.hpp"
#include "core/ranking.hpp"
#include "core/search.hpp"
#include "core/types.hpp"

namespace clubmoss {

/// Raw inputs for one complete run. The request is never mutated and none of its fields
/// are trusted as already validated.
struct RunRequest {
    BilingualFeatures features{};
    ConfigDraft config{};
    SearchParams params{};
};

/// Evaluation accounting and observation-only stage timings for one successful run.
///
/// Evaluation counts are semantic data and always participate in equality. Stage durations are
/// measured in milliseconds with a local monotonic clock and must never influence any decision,
/// count, ordering, or repeatability comparison. `operator==` compares every stored field,
/// including timings; use `same_semantics` for the timing-free comparison used by `RunResult`.
struct RunStats {
    uz calibration_evaluations{};
    uz search_evaluations{};
    fp validation_problem_ms{};
    fp calibration_ms{};
    /// QWERTY evaluation with the frozen calibration, separate from main search accounting.
    fp baseline_ms{};
    /// Search core only; excludes calibration, baseline, and ranking/finalization.
    fp search_ms{};
    /// Baseline ranking, candidate filtering/deduplication, and result assembly.
    fp ranking_finalization_ms{};
    /// Whole-run wall time covering every stage above.
    fp total_ms{};

    [[nodiscard]] auto same_semantics(const RunStats& other) const noexcept -> bool {
        return calibration_evaluations == other.calibration_evaluations
               and search_evaluations == other.search_evaluations;
    }

    auto operator==(const RunStats&) const -> bool = default;
};

namespace detail {

struct RunResultAccess;

} // namespace detail

/// Complete successful run result. Validated config/calibration are exposed only through read-only
/// accessors so callers cannot assemble or mutate a result that appears to have passed `run`.
class RunResult {
public:
    RunResult(const RunResult&) = default;
    RunResult(RunResult&&) noexcept = default;
    auto operator=(const RunResult&) -> RunResult& = default;
    auto operator=(RunResult&&) noexcept -> RunResult& = default;

    /// Semantic result equality: compares effective config/params, calibration, baseline and its
    /// rank, ranked candidates and ranks, search summary, and both evaluation counts. Only the
    /// observed stage durations in `stats` are excluded.
    [[nodiscard]] auto operator==(const RunResult& other) const -> bool;

    [[nodiscard]] auto config() const noexcept -> const Config& {
        return config_;
    }

    [[nodiscard]] auto params() const noexcept -> const SearchParams& {
        return params_;
    }

    [[nodiscard]] auto calibration() const noexcept -> const Calibration& {
        return calibration_;
    }

    [[nodiscard]] auto baseline() const noexcept -> const BaselineResult& {
        return baseline_;
    }

    [[nodiscard]] auto ranked_candidates() const noexcept -> const std::vector<RankedCandidate>& {
        return ranked_candidates_;
    }

    [[nodiscard]] auto search() const noexcept -> const SearchSummary& {
        return search_;
    }

    [[nodiscard]] auto stats() const noexcept -> const RunStats& {
        return stats_;
    }

private:
    friend struct detail::RunResultAccess;

    RunResult(
        Config config,
        SearchParams params,
        Calibration calibration,
        BaselineResult baseline,
        std::vector<RankedCandidate> ranked_candidates,
        SearchSummary search,
        RunStats stats
    ) noexcept;

    Config config_;
    SearchParams params_;
    Calibration calibration_;
    BaselineResult baseline_;
    std::vector<RankedCandidate> ranked_candidates_;
    SearchSummary search_;
    RunStats stats_;
};

/// Runs validation/problem construction, calibration, QWERTY baseline evaluation, search, and
/// ranking from raw in-memory inputs.
///
/// Runtime hooks are forwarded unchanged to `search`; stage measurement uses a local monotonic
/// clock only for `RunStats` and never reads or influences control decisions. Failures propagate
/// as `CoreError` without a partial result. A feasible QWERTY baseline receives a joint rank with
/// the returned feasible candidates but is never appended to `ranked_candidates`. The candidate
/// subset and order come from search's feasible Top-K, filtered for feasibility and deduplicated
/// by full layout content before `rank_feasible` assigns joint ranks.
[[nodiscard]] auto run(
    const RunRequest& request,
    const RunHooks& hooks = RunHooks{}
) -> std::expected<RunResult, CoreError>;

} // namespace clubmoss
