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
    std::uint64_t seed{DEFAULT_SEED};
    uz evaluation_budget{DEFAULT_EVALUATION_BUDGET};
    uz top_k{DEFAULT_TOP_K};
    fp flaw_penalty{DEFAULT_FLAW_PENALTY};
    std::optional<std::uint64_t> time_limit_ms{};
};

/// Semantic validation shared by CLI and core search entry points.
[[nodiscard]] auto validate_search_params(const SearchParams& params) -> std::expected<void, CoreError>;

/// Why a search stopped. Every reason is a normal, successful search result.
enum class StopReason : std::uint8_t {
    /// The main search evaluation budget was spent.
    BudgetExhausted = 0,
    /// A run completed its epoch cap or stagnation limit without a restart-stagnation verdict.
    EpochStagnation,
    /// At least one restart occurred and the final run did not strictly improve the archive best.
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

/// Optional runtime inputs. An empty function means that facility is unavailable.
///
/// Stop reasons are ranked: `Cancelled` > `TimeLimitExceeded` > `BudgetExhausted` >
/// `SearchSpaceExhausted` > `EpochStagnation`/`RestartStagnation`. Once a reason is accepted, a
/// later checkpoint or natural verdict may replace it only with a strictly higher-ranked reason;
/// equal or lower-ranked verdicts never downgrade it.
///
/// Control checkpoints poll `cancel_requested` first (when present); a true predicate returns
/// `Cancelled` without reading the clock. Otherwise, when `params.time_limit_ms` is configured,
/// they read `monotonic_clock_ms` and return `TimeLimitExceeded` when
/// `now - start >= time_limit_ms`. The start reading is captured once after validation. The
/// checkpoints then return `BudgetExhausted` when the main budget is spent. A configured limit
/// without `monotonic_clock_ms` fails before any evaluation or progress callback with an
/// `InternalError`, code `MonotonicClockMissing`, and field path `hooks.monotonic_clock_ms`.
/// Without a configured limit the clock hook is never called; absent functions are never called.
///
/// Checkpoints run once at start before the first evaluation, immediately before each
/// initial-population and funded-child evaluation, after an initial-population loop not cut short
/// by a control stop, after a child batch that was not abandoned mid-way by a control or
/// space-exhaustion stop (including budget-short batches), and before final result assembly. A
/// batch abandoned mid-way skips the rest of its work and proceeds to final assembly. A complete
/// batch whose final child exhausts the space is still merged and counted before its boundary
/// checkpoint. A restart is entered at the boundary checkpoint that ends the preceding run. At
/// the final checkpoint only a strictly higher-ranked control verdict can replace the accepted
/// reason; for example, `BudgetExhausted` cannot downgrade an accepted `Cancelled` or
/// `TimeLimitExceeded`.
struct RunHooks {
    std::function<fp()> monotonic_clock_ms{};
    std::function<bool()> cancel_requested{};
    std::function<void(const ProgressSnapshot&)> progress{};
};

/// Runs the deterministic single-threaded population search within `params.evaluation_budget`.
///
/// Validation order: calibration domain mismatch, invalid search parameters, then a missing
/// monotonic clock hook when a time limit is configured. The frozen calibration is only read,
/// never recalibrated or rebound, and no calibration counter is changed. Runtime hooks follow the
/// checkpoint, precedence and failure rules documented on `RunHooks`.
///
/// Search is one initial run plus at most `max_restarts` restarted runs. Each run starts with a
/// fresh initial population of `population_size` layouts from the continuing deterministic RNG
/// stream (small enumerable spaces are enumerated without consuming RNG) and completes at most
/// `max_epochs` epochs. Each epoch mutates every selected parent with one same-zone value swap,
/// evaluates the affordable children prefix, merges parents and children by search loss
/// (`total_score + flaw_penalty * violation_count`, then full layout ASCII order) and keeps the
/// first `population_size` unique layouts as the next parents. An epoch is complete only after
/// every selected parent's child was funded, evaluated and merged; a budget-short batch keeps its
/// archive insertions but does not count as a completed epoch.
///
/// Stagnation uses the global archive-best search loss. The reference for a run's first epoch is
/// the archive best after that run's initial population. A completed epoch strictly below the
/// reference resets the per-run consecutive stagnation counter to zero and updates the reference;
/// every other completed epoch increments it. A run ends when the counter reaches
/// `epoch_stagnation_limit` or the run completes `max_epochs`. With restarts remaining, the run
/// ends by incrementing `restarts`, discarding parents and resetting per-run epoch and stagnation
/// counters before the next initial population. With no restarts remaining, the reason is
/// `RestartStagnation` if at least one restart occurred and the archive best after the final run
/// is not strictly below its value at that run's start; otherwise it is `EpochStagnation`. Zero
/// `max_epochs` and zero `max_restarts` therefore still terminate.
///
/// The archive is unbounded and unique by complete layout content. Space exhaustion is checked
/// immediately after every initial-population and child evaluation, before any next evaluation.
/// When the legal layout count (the product of per-zone factorials; one for no zones) is known in
/// uint64 and equals the archive's unique count, search stops without evaluating another draft. If
/// that same evaluation also spent the budget, `BudgetExhausted` wins; if budget remains,
/// `SearchSpaceExhausted` is accepted. A batch cut short this way is incomplete: its evaluated
/// children stay archived, but it is not merged and does not increment `epochs`, stagnate or
/// restart. If the final child of a complete batch exhausts the space, the batch is merged and
/// counted before stopping. Budget exhaustion without exhaustion of the known space is resolved at
/// the checkpoints; a budget-short batch is not counted as a completed epoch. Only feasible
/// archived layouts enter `feasible_top_k`, ordered by the report ranking comparator and capped at
/// `top_k`. Zero feasible candidates, timeout and cancellation are successful outcomes carrying the
/// archive, top-k and summary through the stop point.
///
/// Progress snapshots use `RunPhase::Search`, `completed = evaluations_used`,
/// `budget_total = evaluation_budget`, the current archive `best_loss`, and cumulative `epochs`
/// and `restarts`. `reserved` is the funded child count of the active epoch batch once claimed
/// and zero outside a batch. Snapshots are emitted exactly: at start before the start checkpoint;
/// after each run's initial-population loop (possibly truncated); before each child batch with
/// `reserved = funded`; once after each child batch (completed epoch, budget-short batch, or a
/// batch abandoned by a control or space-exhaustion stop; a completed epoch is already counted);
/// immediately after each restart increments `restarts`; and at final stop after the summary is
/// final. Observer calls never feed back into RNG, evaluation, stop, archive or top-k decisions.
[[nodiscard]] auto search(
    const Problem& problem,
    const Calibration& calibration,
    const SearchParams& params,
    const RunHooks& hooks = RunHooks{}
) -> std::expected<SearchOutcome, CoreError>;

}
