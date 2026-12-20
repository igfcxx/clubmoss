#pragma once

#include <algorithm>
#include <cmath>

#include "core/types.hpp"

namespace clubmoss {

/// Numeric policy 1 tolerances for calibration consistency checks.
inline constexpr fp NUMERIC_ABS_TOL = 1e-9;
inline constexpr fp NUMERIC_REL_TOL = 1e-9;

/// @return `abs(a - b) <= abs_tol + rel_tol * max(abs(a), abs(b))`.
[[nodiscard]] inline auto within_tolerance(const fp a, const fp b) noexcept -> bool {
    return std::abs(a - b) <= NUMERIC_ABS_TOL + NUMERIC_REL_TOL * std::max(std::abs(a), std::abs(b));
}

} // namespace clubmoss
