#pragma once

#include <expected>
#include <optional>
#include <vector>

#include "core/calibration.hpp"
#include "core/errors.hpp"
#include "core/evaluation.hpp"
#include "core/layout.hpp"
#include "core/problem.hpp"
#include "core/types.hpp"

namespace clubmoss {

/// A layout paired with its complete evaluation.
struct EvaluatedCandidate {
    Layout layout;
    Evaluation evaluation;

    auto operator==(const EvaluatedCandidate&) const -> bool = default;
};

/// A feasible candidate with its one-based competition rank.
struct RankedCandidate {
    EvaluatedCandidate candidate;
    uz rank{};

    auto operator==(const RankedCandidate&) const -> bool = default;
};

/// QWERTY baseline. `rank` is set only when the baseline is feasible and has been ranked.
struct BaselineResult {
    Layout layout;
    Evaluation evaluation;
    std::optional<uz> rank{};

    auto operator==(const BaselineResult&) const -> bool = default;
};

/// Deterministic ranking order: total score ascending, then Chinese and English raw key, movement,
/// and sequence costs ascending in canonical slot order, then the full 0-29 layout ASCII sequence.
[[nodiscard]] auto rank_before(const EvaluatedCandidate& left, const EvaluatedCandidate& right) noexcept -> bool;

/// @return True when neither candidate ranks before the other, so both share one rank.
[[nodiscard]] auto rank_tied(const EvaluatedCandidate& left, const EvaluatedCandidate& right) noexcept -> bool;

/// Sorts feasible candidates with `rank_before` and assigns one-based competition ranks
/// (1, 2, 2, 4): candidates that tie share the lowest rank of their group. Infeasible candidates
/// are excluded. When `baseline` is non-null, a feasible baseline is ranked as one entrant together
/// with the candidates and occupies a rank, which is stored in `baseline->rank`; the returned vector
/// holds only candidates. An infeasible baseline gets an empty rank and does not enter the ranking.
/// This function does not deduplicate candidates by layout: every feasible input is retained, so
/// callers forming the final unique ranking must deduplicate feasible candidates by layout content
/// before ranking. The output order is deterministic and independent of input order.
[[nodiscard]] auto rank_feasible(
    std::vector<EvaluatedCandidate> candidates,
    BaselineResult* baseline = nullptr
) -> std::vector<RankedCandidate>;

/// Evaluates QWERTY with the caller's frozen calibration under the same rules as every candidate.
/// `rank` is left empty; pass the result to `rank_feasible` to assign a rank when feasible.
[[nodiscard]] auto evaluate_baseline(const Problem& problem, const Calibration& calibration)
    -> std::expected<BaselineResult, CoreError>;

} // namespace clubmoss
