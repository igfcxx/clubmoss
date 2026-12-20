#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <vector>

#include "core/errors.hpp"
#include "core/ranking.hpp"
#include "core/types.hpp"

namespace clubmoss {

inline constexpr std::uint64_t DEFAULT_SEED = 0;
inline constexpr uz DEFAULT_EVALUATION_BUDGET = 4800;
inline constexpr uz DEFAULT_TOP_K = 5;
inline constexpr fp DEFAULT_FLAW_PENALTY = 0.01;

/// Public CLI search request. Fields are plain values; every public entry validates before use.
struct SearchParams {
    std::uint64_t seed{0};
    uz evaluation_budget{4800};
    uz top_k{5};
    fp flaw_penalty{0.01};
    std::optional<std::uint64_t> time_limit_ms{};
};

/// Semantic validation shared by CLI and core search entry points.
[[nodiscard]] auto validate_search_params(const SearchParams& params) -> std::expected<void, CoreError>;

/// Why a search stopped. Every reason is a normal, successful search result.
enum class StopReason : std::uint8_t {
    /// The main search evaluation budget was spent.
    BudgetExhausted = 0,
    /// No strict improvement occurred for the configured number of epochs.
    EpochStagnation,
    /// No strict archive-best improvement occurred for the configured number of restarts.
    RestartStagnation,
    /// Every legal layout is already known.
    SearchSpaceExhausted,
    /// The injected monotonic clock reached the requested time limit.
    TimeLimitExceeded,
    /// The injected cancellation predicate reported a request to stop.
    Cancelled,
};

/// Counters for the unbounded content-unique archive. Inserted counts successful first insertions,
/// duplicate counts evaluated layouts whose content was already archived.
struct ArchiveStats {
    uz inserted_count{};
    uz duplicate_count{};
    uz evicted_count{};
    bool truncated{};

    auto operator==(const ArchiveStats&) const -> bool = default;
};

/// Search-only accounting. `best_loss` is the minimum search loss in the archive, never a report score.
struct SearchSummary {
    uz evaluations_used{};
    uz epochs{};
    uz restarts{};
    StopReason stop_reason{StopReason::BudgetExhausted};
    ArchiveStats archive_stats{};
    std::optional<fp> best_loss{};

    auto operator==(const SearchSummary&) const -> bool = default;
};

/// Search phase result. `feasible_top_k` is ranked by the report comparator, while `archive` is every
/// unique evaluated layout in first-evaluation order and may contain infeasible layouts.
struct SearchOutcome {
    std::vector<EvaluatedCandidate> feasible_top_k{};
    std::vector<EvaluatedCandidate> archive{};
    SearchSummary summary{};

    auto operator==(const SearchOutcome&) const -> bool = default;
};

enum class RunPhase : std::uint8_t {
    Validation = 0,
    Calibration,
    Search,
    Reporting,
};

/// Borrow-free observation of one run phase.
struct ProgressSnapshot {
    RunPhase phase{RunPhase::Validation};
    uz completed{};
    uz reserved{};
    uz budget_total{};
    std::optional<fp> best_loss{};
    uz epochs{};
    uz restarts{};

    auto operator==(const ProgressSnapshot&) const -> bool = default;
};

/// Optional runtime inputs. An empty function means that facility is unavailable. Search validates
/// `time_limit_ms` but does not read a clock, poll cancellation or emit progress in this version.
struct RunHooks {
    std::function<fp()> monotonic_clock_ms{};
    std::function<bool()> cancel_requested{};
    std::function<void(const ProgressSnapshot&)> progress{};
};

/// Runs the deterministic single-threaded population search within `params.evaluation_budget`.
///
/// Validation order: calibration domain mismatch, then invalid search parameters. The frozen
/// calibration is only read, never recalibrated or rebound, and no calibration counter is changed.
/// Each generation mutates every selected parent with one same-zone value swap, evaluates the
/// affordable children prefix, merges parents and children by search loss
/// (`total_score + flaw_penalty * violation_count`, then full layout ASCII order) and keeps the
/// first `population_size` unique layouts as the next parents. The archive is unbounded and unique
/// by complete layout content. Only feasible archived layouts enter `feasible_top_k`, ordered by
/// the report ranking comparator and capped at `top_k`.
[[nodiscard]] auto search(
    const Problem& problem,
    const Calibration& calibration,
    const SearchParams& params,
    const RunHooks& hooks = RunHooks{}
) -> std::expected<SearchOutcome, CoreError>;

} // namespace clubmoss
