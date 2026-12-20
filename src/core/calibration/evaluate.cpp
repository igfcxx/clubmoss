#include "core/evaluation.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "core/calibration.hpp"
#include "core/config.hpp"
#include "core/corpus.hpp"
#include "core/errors.hpp"
#include "core/layout.hpp"
#include "core/metric.hpp"
#include "core/metric/detail/_layout_rejection.hpp"
#include "core/numeric.hpp"
#include "core/problem.hpp"
#include "core/types.hpp"

namespace clubmoss {

namespace {

auto calibration_error(const CoreErrorCode code, const MetricSlot slot) -> CoreError {
    return CoreError{
        .category = CoreErrorCategory::CalibrationMismatch,
        .code = code,
        .context =
            ErrorContext{
                .field_path = "calibration",
                .slot = slot,
            },
    };
}

auto validate_calibration(const Calibration& calibration) -> std::optional<CoreError> {
    for (uz index = 0; index < METRIC_SLOT_COUNT; ++index) {
        const MetricSlot expected = *MetricSlot::from_index(index);
        const CalibrationSlot& slot = calibration.slots[index];
        if (slot.slot != expected) {
            return calibration_error(CoreErrorCode::CalibrationSlotMissing, expected);
        }

        const MetricRange& range = slot.range;
        if (not std::isfinite(range.min) or not std::isfinite(range.max) or range.min > range.max) {
            return calibration_error(CoreErrorCode::CalibrationRangeInvalid, expected);
        }
        if (std::to_underlying(range.basis) > std::to_underlying(RangeBasis::Constant)) {
            return calibration_error(CoreErrorCode::CalibrationRangeInvalid, expected);
        }
        switch (range.basis) {
            case RangeBasis::Analytic:
                // Analytic constancy is proven and carried as `Constant`; a zero span here is malformed.
                if (range.min == range.max) {
                    return calibration_error(CoreErrorCode::CalibrationRangeInvalid, expected);
                }
                break;
            case RangeBasis::Searched:
                // A non-exhaustive search can legitimately sample a single value only; equal
                // endpoints form a valid degenerate sampled range, not a proven constant.
                break;
            case RangeBasis::Constant:
                if (range.min != range.max) {
                    return calibration_error(CoreErrorCode::CalibrationRangeInvalid, expected);
                }
                break;
        }
    }
    return std::nullopt;
}

auto normalize_value(const MetricRange& range, const fp raw, const MetricSlot slot)
    -> std::expected<NormalizedValue, CoreError> {
    if (not std::isfinite(raw)) {
        return std::unexpected(CoreError{
            .category = CoreErrorCategory::InternalError,
            .code = CoreErrorCode::NotFinite,
            .context =
                ErrorContext{
                    .field_path = "evaluation",
                    .slot = slot,
                },
        });
    }

    if (range.basis == RangeBasis::Constant) {
        if (not within_tolerance(raw, range.min)) {
            return std::unexpected(calibration_error(CoreErrorCode::ConstantRangeDeviation, slot));
        }
        return NormalizedValue{.unclamped = 0.0, .normalized = 0.0, .clamp_count = 0};
    }

    if (range.min == range.max) {
        // Degenerate sampled range: the mathematical span is zero, so `unclamped` is reported as the
        // clamped direction value and only the side of the sampled point decides the normalization.
        if (within_tolerance(raw, range.min)) {
            return NormalizedValue{.unclamped = 0.0, .normalized = 0.0, .clamp_count = 0};
        }
        if (raw < range.min) {
            return NormalizedValue{.unclamped = 0.0, .normalized = 0.0, .clamp_count = 1};
        }
        return NormalizedValue{.unclamped = 1.0, .normalized = 1.0, .clamp_count = 1};
    }

    const fp unclamped = (raw - range.min) / (range.max - range.min);
    if (raw < range.min) {
        return NormalizedValue{.unclamped = unclamped, .normalized = 0.0, .clamp_count = 1};
    }
    if (raw > range.max) {
        return NormalizedValue{.unclamped = unclamped, .normalized = 1.0, .clamp_count = 1};
    }
    return NormalizedValue{.unclamped = unclamped, .normalized = unclamped, .clamp_count = 0};
}

template <uz N>
auto top_k_ngrams(const std::span<const NgramFreqEntry<N>> table, const uz k)
    -> std::vector<const NgramFreqEntry<N>*> {
    std::vector<const NgramFreqEntry<N>*> selected;
    selected.reserve(table.size());
    for (const NgramFreqEntry<N>& entry : table) {
        selected.push_back(&entry);
    }
    std::ranges::sort(selected, [](const NgramFreqEntry<N>* left, const NgramFreqEntry<N>* right) {
        if (left->count != right->count) {
            return left->count > right->count;
        }
        for (uz index = 0; index < N; ++index) {
            if (left->keys[index] != right->keys[index]) {
                return left->keys[index] < right->keys[index];
            }
        }
        return false;
    });
    if (selected.size() > k) {
        selected.resize(k);
    }
    return selected;
}

/// Veto thresholds compare intended values, not rounded arithmetic: a value inside numeric policy 1
/// tolerance of its threshold is equal to it; only a larger excess is a violation.
auto exceeds_threshold(const fp actual, const fp threshold) noexcept -> bool {
    return actual > threshold and not within_tolerance(actual, threshold);
}

auto build_veto_report(
    const Problem& problem,
    const Layout& layout,
    const Language language,
    const UsageTotals& usage,
    const RawCosts& raw_costs
) -> VetoReport {
    const MetricTables& tables = problem.tables();
    const VetoLimits& limits = problem.config().limits();
    const CorpusProfile& profile = problem.corpus().profile(language);
    VetoReport report;

    // Finger and hand usage shares.
    for (uz index = 0; index < FINGER_COUNT; ++index) {
        const Finger finger = static_cast<Finger>(index);
        if (is_thumb(finger)) {
            continue;
        }
        const fp actual = usage.finger_usage[index];
        const fp threshold = limits.finger_use_limits()[index];
        if (exceeds_threshold(actual, threshold)) {
            report.violations.push_back(VetoViolation{
                .rule = VetoRule::FingerUsage,
                .finger = finger,
                .actual = actual,
                .threshold = threshold,
            });
        }
    }
    const fp hand_usage_deviation = std::abs(usage.left_usage - 0.5);
    if (exceeds_threshold(hand_usage_deviation, limits.hand_use_imbalance_limit())) {
        report.violations.push_back(VetoViolation{
            .rule = VetoRule::HandUsageImbalance,
            .actual = hand_usage_deviation,
            .threshold = limits.hand_use_imbalance_limit(),
        });
    }

    // Movement shares are meaningful only against a positive raw movement cost. Thumbs participate
    // in the hand totals and the shared denominator, but have no per-thumb veto of their own.
    if (raw_costs.dis_cost > 0.0) {
        for (uz index = 0; index < FINGER_COUNT; ++index) {
            const Finger finger = static_cast<Finger>(index);
            if (is_thumb(finger)) {
                continue;
            }
            const fp actual = usage.finger_movement[index] / raw_costs.dis_cost;
            const fp threshold = limits.finger_mov_limits()[index];
            if (exceeds_threshold(actual, threshold)) {
                report.violations.push_back(VetoViolation{
                    .rule = VetoRule::FingerMovementShare,
                    .finger = finger,
                    .actual = actual,
                    .threshold = threshold,
                });
            }
        }
        const fp hand_movement_deviation = std::abs(usage.left_movement / raw_costs.dis_cost - 0.5);
        if (exceeds_threshold(hand_movement_deviation, limits.hand_mov_imbalance_limit())) {
            report.violations.push_back(VetoViolation{
                .rule = VetoRule::HandMovementImbalance,
                .actual = hand_movement_deviation,
                .threshold = limits.hand_mov_imbalance_limit(),
            });
        }
    }

    // Top-k n-gram pain: one entry is one veto even when both trigram segments exceed the threshold.
    const fp allowed_pain_cost = tables.pain_cost_of(limits.allowed_pain_level());
    const auto record_pain = [&report, allowed_pain_cost](const auto& entry, const fp actual) {
        if (exceeds_threshold(actual, allowed_pain_cost)) {
            VetoViolation violation{
                .rule = VetoRule::NgramPain,
                .actual = actual,
                .threshold = allowed_pain_cost,
            };
            violation.keys.assign(entry.keys.begin(), entry.keys.end());
            report.violations.push_back(std::move(violation));
        }
    };
    for (const NgramFreqEntry<2>* entry : top_k_ngrams<2>(profile.bigram_table(), limits.top_k_ngrams())) {
        const fp actual = tables.pain_cost_between(
            layout.pos_of(entry->keys[0]),
            layout.pos_of(entry->keys[1])
        );
        record_pain(*entry, actual);
    }
    for (const NgramFreqEntry<3>* entry : top_k_ngrams<3>(profile.trigram_table(), limits.top_k_ngrams())) {
        const fp actual = std::max(
            tables.pain_cost_between(layout.pos_of(entry->keys[0]), layout.pos_of(entry->keys[1])),
            tables.pain_cost_between(layout.pos_of(entry->keys[1]), layout.pos_of(entry->keys[2]))
        );
        record_pain(*entry, actual);
    }
    return report;
}

} // anonymous namespace

auto evaluate(const Problem& problem, const Calibration& calibration, const Layout& layout)
    -> std::expected<Evaluation, CoreError> {
    if (calibration.domain_id != problem.calibration_domain_id()) {
        return std::unexpected(CoreError{
            .category = CoreErrorCategory::CalibrationMismatch,
            .code = CoreErrorCode::CalibrationDomainMismatch,
            .context =
                ErrorContext{
                    .field_path = "calibration",
                },
        });
    }
    if (auto rejection = detail::layout_rejection(problem.config().layout(), layout); rejection.has_value()) {
        return std::unexpected(std::move(*rejection));
    }
    if (auto invalid = validate_calibration(calibration); invalid.has_value()) {
        return std::unexpected(std::move(*invalid));
    }

    Evaluation evaluation;
    std::array<UsageTotals, LANGUAGE_COUNT> usage{};
    for (uz language_index = 0; language_index < LANGUAGE_COUNT; ++language_index) {
        const Language language = static_cast<Language>(language_index);
        const auto raw_costs = compute_raw_costs(problem, layout, language);
        if (not raw_costs.has_value()) {
            return std::unexpected(raw_costs.error());
        }
        const auto usage_totals = compute_usage_totals(problem, layout, language);
        if (not usage_totals.has_value()) {
            return std::unexpected(usage_totals.error());
        }
        evaluation.raw_costs[language_index] = *raw_costs;
        usage[language_index] = *usage_totals;
    }

    evaluation.total_score = 0.0;
    for (uz index = 0; index < METRIC_SLOT_COUNT; ++index) {
        const MetricSlot slot = *MetricSlot::from_index(index);
        const MetricRange& range = calibration.slots[index].range;
        const fp raw = evaluation.raw_costs[std::to_underlying(slot.language)].at(slot.metric);
        const auto normalized = normalize_value(range, raw, slot);
        if (not normalized.has_value()) {
            return std::unexpected(normalized.error());
        }
        evaluation.normalized[index] = *normalized;
        const fp weight = problem.config().weights().at(slot.language, slot.metric);
        const fp contribution = weight == 0.0 ? 0.0 : weight * normalized->normalized;
        evaluation.contributions[index] = contribution;
        evaluation.total_score += contribution;
    }

    evaluation.violation_count = 0;
    for (uz language_index = 0; language_index < LANGUAGE_COUNT; ++language_index) {
        const Language language = static_cast<Language>(language_index);
        evaluation.vetoes[language_index] = build_veto_report(
            problem,
            layout,
            language,
            usage[language_index],
            evaluation.raw_costs[language_index]
        );
        evaluation.violation_count += evaluation.vetoes[language_index].violation_count();
    }
    evaluation.feasible = evaluation.violation_count == 0;
    return evaluation;
}

} // namespace clubmoss
