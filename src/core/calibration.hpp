#pragma once

#include <cstdint>
#include <string>

#include "core/digest.hpp"
#include "core/types.hpp"

namespace clubmoss {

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

} // namespace clubmoss
