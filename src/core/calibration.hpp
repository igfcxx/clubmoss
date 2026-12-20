#pragma once

#include <array>
#include <cstdint>
#include <expected>
#include <string>

#include "core/digest.hpp"
#include "core/errors.hpp"
#include "core/types.hpp"

namespace clubmoss {

class Problem;

inline constexpr std::uint32_t CALIBRATION_ALGORITHM_VERSION = 1;
inline constexpr std::uint32_t NUMERIC_POLICY_VERSION = 1;
inline constexpr std::uint64_t CALIBRATION_SEED = 0x434C55424D4F5353ULL;
inline constexpr uz CALIBRATION_EVALUATION_BUDGET = 1024;

/// Calibration-owned inputs that participate in `CalibrationDomainId` but never in scoring identity.
struct CalibrationPolicy {
    std::uint32_t algorithm_version{};
    std::uint32_t numeric_policy_version{};
    std::uint64_t seed{};
    uz evaluation_budget{};

    auto operator==(const CalibrationPolicy&) const -> bool = default;
};

inline constexpr CalibrationPolicy CALIBRATION_POLICY{
    .algorithm_version = CALIBRATION_ALGORITHM_VERSION,
    .numeric_policy_version = NUMERIC_POLICY_VERSION,
    .seed = CALIBRATION_SEED,
    .evaluation_budget = CALIBRATION_EVALUATION_BUDGET,
};

/// Opaque content identity binding calibration-dependent work to one problem.
struct CalibrationDomainId {
    Digest256 value{};

    [[nodiscard]] auto to_hex() const -> std::string;
    auto operator==(const CalibrationDomainId&) const -> bool = default;
};

/// How a frozen metric range was established.
enum class RangeBasis : std::uint8_t {
    /// Exact extrema derived from the rearrangement inequality for key cost.
    Analytic = 0,
    /// Extrema sampled by the calibration search; may be a degenerate point range.
    Searched,
    /// Constancy over the entire legal layout space is proven.
    Constant,
};

/// Closed interval of raw costs. `Constant` requires proof over the whole legal layout space, so
/// `min == max` alone does not imply `Constant`: an unproven sampled slot stays `Searched`.
struct MetricRange {
    RangeBasis basis{RangeBasis::Analytic};
    fp min{};
    fp max{};

    auto operator==(const MetricRange&) const -> bool = default;
};

/// One frozen metric slot with its own calibration evaluation count.
struct CalibrationSlot {
    MetricSlot slot{};
    MetricRange range{};
    uz evaluations_used{};

    auto operator==(const CalibrationSlot&) const -> bool = default;
};

/// Frozen six-slot calibration bound to one problem identity.
struct Calibration {
    std::array<CalibrationSlot, METRIC_SLOT_COUNT> slots{};
    uz evaluations_used{};
    CalibrationDomainId domain_id{};

    [[nodiscard]] constexpr auto at(MetricSlot slot) const noexcept -> const CalibrationSlot& {
        return slots[slot.index()];
    }

    auto operator==(const Calibration&) const -> bool = default;
};

/// Freezes all six raw-cost ranges for `problem` without touching search state or budgets.
[[nodiscard]] auto calibrate(const Problem& problem) -> std::expected<Calibration, CoreError>;

} // namespace clubmoss
