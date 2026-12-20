#pragma once

#include <array>
#include <cstdint>
#include <expected>
#include <optional>
#include <utility>
#include <vector>

#include "core/calibration.hpp"
#include "core/errors.hpp"
#include "core/layout.hpp"
#include "core/metric.hpp"
#include "core/problem.hpp"
#include "core/types.hpp"

namespace clubmoss {

/// One slot's Min-Max normalization result.
///
/// A `Constant` range returns all zeros when raw is within tolerance of the constant and is a
/// `CalibrationMismatch` otherwise. A degenerate `Searched` range (`min == max`) is nonconstant:
/// raw within tolerance of the sampled value returns all zeros; raw below it returns
/// `normalized = 0, clamp_count = 1` (`unclamped = 0`); raw above it returns
/// `normalized = 1, clamp_count = 1` (`unclamped = 1`). It never raises `ConstantRangeDeviation`.
struct NormalizedValue {
    fp unclamped{}; ///< `(raw - min) / (max - min)`; zero for constant and degenerate boundary values.
    fp normalized{}; ///< Final value clamped into `[0, 1]`.
    uz clamp_count{}; ///< Zero or one: whether normalization clamped the raw value.

    auto operator==(const NormalizedValue&) const -> bool = default;
};

/// The five per-language veto rules. Thresholds are exclusive: a violation requires `actual > threshold`.
enum class VetoRule : std::uint8_t {
    FingerUsage = 0,
    HandUsageImbalance,
    FingerMovementShare,
    HandMovementImbalance,
    NgramPain,
};

/// One triggered veto with the checked object and its actual and threshold values.
///
/// Finger rules set `finger`. The two hand imbalance rules leave `finger` and `keys` empty because
/// they compare both hands; `actual` is the absolute deviation from 0.5. N-gram pain sets `keys` to
/// the offending 2- or 3-key sequence. All values are raw ratios or mapped pain costs, not normalized.
struct VetoViolation {
    VetoRule rule{VetoRule::FingerUsage};
    std::optional<Finger> finger{};
    std::vector<KeyVal> keys{};
    fp actual{};
    fp threshold{};

    auto operator==(const VetoViolation&) const -> bool = default;
};

/// Vetoes triggered by one language profile, in deterministic rule order.
struct VetoReport {
    std::vector<VetoViolation> violations{};

    [[nodiscard]] auto violation_count() const noexcept -> uz {
        return violations.size();
    }

    [[nodiscard]] auto empty() const noexcept -> bool {
        return violations.empty();
    }

    auto operator==(const VetoReport&) const -> bool = default;
};

/// Complete, immutable result of one layout evaluation. Numeric fields are retained when infeasible.
struct Evaluation {
    std::array<RawCosts, LANGUAGE_COUNT> raw_costs{};
    std::array<NormalizedValue, METRIC_SLOT_COUNT> normalized{};
    std::array<fp, METRIC_SLOT_COUNT> contributions{};
    fp total_score{};
    std::array<VetoReport, LANGUAGE_COUNT> vetoes{};
    uz violation_count{};
    bool feasible{};

    [[nodiscard]] constexpr auto raw_at(const Language language, const MetricId metric) const noexcept -> fp {
        return raw_costs[std::to_underlying(language)].at(metric);
    }

    [[nodiscard]] constexpr auto normalized_at(const MetricSlot slot) const noexcept -> const NormalizedValue& {
        return normalized[slot.index()];
    }

    [[nodiscard]] constexpr auto normalized_at(const Language language, const MetricId metric) const noexcept
        -> const NormalizedValue& {
        return normalized_at(MetricSlot{.language = language, .metric = metric});
    }

    [[nodiscard]] constexpr auto contribution_at(const MetricSlot slot) const noexcept -> fp {
        return contributions[slot.index()];
    }

    [[nodiscard]] constexpr auto contribution_at(const Language language, const MetricId metric) const noexcept -> fp {
        return contribution_at(MetricSlot{.language = language, .metric = metric});
    }

    [[nodiscard]] constexpr auto veto_report(const Language language) const noexcept -> const VetoReport& {
        return vetoes[std::to_underlying(language)];
    }

    auto operator==(const Evaluation&) const -> bool = default;
};

/// Evaluates `layout` with the problem's validated model and the caller's frozen calibration.
///
/// Failure order: calibration domain mismatch, layout not accepted by the plan, malformed or missing
/// calibration slot/range, non-finite raw cost, and constant-range deviation. No numeric state is
/// modified and no partial `Evaluation` is returned on failure. Triggered vetoes are not errors.
/// Veto thresholds are strict: `actual` violates whenever it is greater than `threshold`; equality
/// passes and no numeric-policy tolerance applies to veto comparisons. See `NormalizedValue` for
/// degenerate range policy.
[[nodiscard]] auto evaluate(const Problem& problem, const Calibration& calibration, const Layout& layout)
    -> std::expected<Evaluation, CoreError>;

} // namespace clubmoss
