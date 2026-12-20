#pragma once

#include <optional>
#include <utility>

#include "core/errors.hpp"
#include "core/layout.hpp"

namespace clubmoss::detail {

/// @return The structured `InvalidLayout` error for a rejected layout, or `nullopt` when accepted.
[[nodiscard]] inline auto layout_rejection(const LayoutPlan& plan, const Layout& layout) -> std::optional<CoreError> {
    const auto violation = plan.check(layout);
    if (not violation.has_value()) {
        return std::nullopt;
    }
    return CoreError{
        .category = CoreErrorCategory::InvalidLayout,
        .code = CoreErrorCode::LayoutNotAccepted,
        .context =
            ErrorContext{
                .field_path = "layout",
                .zone_index = violation->zone_index,
                .position = violation->position,
                .value = violation->value,
            },
    };
}

} // namespace clubmoss::detail
