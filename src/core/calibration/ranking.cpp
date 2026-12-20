#include "core/ranking.hpp"

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

#include "core/calibration.hpp"
#include "core/errors.hpp"
#include "core/evaluation.hpp"
#include "core/layout.hpp"
#include "core/problem.hpp"
#include "core/types.hpp"

namespace clubmoss {

namespace {

auto compare_fp(const fp left, const fp right) noexcept -> int {
    if (left < right) {
        return -1;
    }
    if (right < left) {
        return 1;
    }
    return 0;
}

/// Secondary order used only when `rank_before` already ties: it never splits shared ranks and only
/// makes the physical output sequence independent of the caller's container order.
auto payload_before(const Evaluation& left, const Evaluation& right) noexcept -> bool {
    for (uz index = 0; index < METRIC_SLOT_COUNT; ++index) {
        const NormalizedValue& l = left.normalized[index];
        const NormalizedValue& r = right.normalized[index];
        if (l.clamp_count != r.clamp_count) {
            return l.clamp_count < r.clamp_count;
        }
        if (const int order = compare_fp(l.unclamped, r.unclamped); order != 0) {
            return order < 0;
        }
        if (const int order = compare_fp(l.normalized, r.normalized); order != 0) {
            return order < 0;
        }
    }
    for (uz index = 0; index < METRIC_SLOT_COUNT; ++index) {
        if (const int order = compare_fp(left.contributions[index], right.contributions[index]); order != 0) {
            return order < 0;
        }
    }
    if (left.violation_count != right.violation_count) {
        return left.violation_count < right.violation_count;
    }
    if (left.feasible != right.feasible) {
        return left.feasible < right.feasible;
    }
    for (uz language = 0; language < LANGUAGE_COUNT; ++language) {
        const auto& left_violations = left.vetoes[language].violations;
        const auto& right_violations = right.vetoes[language].violations;
        if (left_violations.size() != right_violations.size()) {
            return left_violations.size() < right_violations.size();
        }
        for (uz index = 0; index < left_violations.size(); ++index) {
            const VetoViolation& l = left_violations[index];
            const VetoViolation& r = right_violations[index];
            if (l.rule != r.rule) {
                return std::to_underlying(l.rule) < std::to_underlying(r.rule);
            }
            if (l.finger.has_value() != r.finger.has_value()) {
                return l.finger.has_value() < r.finger.has_value();
            }
            if (l.finger.has_value() and *l.finger != *r.finger) {
                return std::to_underlying(*l.finger) < std::to_underlying(*r.finger);
            }
            if (l.keys.size() != r.keys.size()) {
                return l.keys.size() < r.keys.size();
            }
            for (uz key = 0; key < l.keys.size(); ++key) {
                if (l.keys[key] != r.keys[key]) {
                    return l.keys[key] < r.keys[key];
                }
            }
            if (const int order = compare_fp(l.actual, r.actual); order != 0) {
                return order < 0;
            }
            if (const int order = compare_fp(l.threshold, r.threshold); order != 0) {
                return order < 0;
            }
        }
    }
    return false;
}

struct RankEntry {
    EvaluatedCandidate candidate;
    bool is_baseline{};
};

auto entry_before(const RankEntry& left, const RankEntry& right) noexcept -> bool {
    if (rank_before(left.candidate, right.candidate)) {
        return true;
    }
    if (rank_before(right.candidate, left.candidate)) {
        return false;
    }
    return payload_before(left.candidate.evaluation, right.candidate.evaluation);
}

} // anonymous namespace

auto rank_before(const EvaluatedCandidate& left, const EvaluatedCandidate& right) noexcept -> bool {
    if (left.evaluation.total_score < right.evaluation.total_score) {
        return true;
    }
    if (right.evaluation.total_score < left.evaluation.total_score) {
        return false;
    }
    for (uz language = 0; language < LANGUAGE_COUNT; ++language) {
        for (uz metric = 0; metric < METRIC_COUNT; ++metric) {
            const fp l = left.evaluation.raw_costs[language].at(static_cast<MetricId>(metric));
            const fp r = right.evaluation.raw_costs[language].at(static_cast<MetricId>(metric));
            if (l < r) {
                return true;
            }
            if (r < l) {
                return false;
            }
        }
    }
    return left.layout < right.layout;
}

auto rank_tied(const EvaluatedCandidate& left, const EvaluatedCandidate& right) noexcept -> bool {
    return not rank_before(left, right) and not rank_before(right, left);
}

auto rank_feasible(
    std::vector<EvaluatedCandidate> candidates,
    BaselineResult* baseline
) -> std::vector<RankedCandidate> {
    std::vector<RankEntry> entries;
    entries.reserve(candidates.size() + (baseline != nullptr ? 1 : 0));
    for (EvaluatedCandidate& candidate : candidates) {
        if (candidate.evaluation.feasible) {
            entries.push_back(RankEntry{.candidate = std::move(candidate), .is_baseline = false});
        }
    }
    if (baseline != nullptr) {
        baseline->rank = std::nullopt;
        if (baseline->evaluation.feasible) {
            entries.push_back(RankEntry{
                .candidate =
                    EvaluatedCandidate{
                        .layout = baseline->layout,
                        .evaluation = baseline->evaluation,
                    },
                .is_baseline = true,
            });
        }
    }

    std::stable_sort(entries.begin(), entries.end(), entry_before);

    std::vector<RankedCandidate> ranked;
    ranked.reserve(entries.size());
    uz previous_rank = 0;
    for (uz position = 0; position < entries.size(); ++position) {
        uz rank = position + 1;
        if (position > 0 and rank_tied(entries[position - 1].candidate, entries[position].candidate)) {
            rank = previous_rank;
        }
        previous_rank = rank;
        if (entries[position].is_baseline) {
            baseline->rank = rank;
            continue;
        }
        ranked.push_back(RankedCandidate{
            .candidate = std::move(entries[position].candidate),
            .rank = rank,
        });
    }
    return ranked;
}

auto evaluate_baseline(const Problem& problem, const Calibration& calibration)
    -> std::expected<BaselineResult, CoreError> {
    const Layout qwerty = Layout::qwerty();
    auto evaluation = evaluate(problem, calibration, qwerty);
    if (not evaluation.has_value()) {
        return std::unexpected(std::move(evaluation.error()));
    }
    return BaselineResult{
        .layout = qwerty,
        .evaluation = std::move(*evaluation),
        .rank = std::nullopt,
    };
}

} // namespace clubmoss
