#pragma once

#include <expected>

#include "core/errors.hpp"
#include "core/layout.hpp"
#include "core/problem.hpp"
#include "core/types.hpp"

namespace clubmoss {

/// Unnormalized raw costs of one language for one layout.
struct RawCosts {
    fp key_cost{};
    fp dis_cost{};
    fp seq_cost{};

    [[nodiscard]] constexpr auto at(MetricId metric) const noexcept -> fp {
        switch (metric) {
            case MetricId::KeyCost:
                return key_cost;
            case MetricId::DisCost:
                return dis_cost;
            case MetricId::SeqCost:
                return seq_cost;
        }
        return key_cost;
    }

    auto operator==(const RawCosts&) const -> bool = default;
};

/// Computes all three raw costs of `language` from the problem's validated profiles and tables.
///
/// @return The raw costs, or `InvalidLayout` when `layout` is not accepted by the problem's plan.
[[nodiscard]] auto compute_raw_costs(
    const Problem& problem,
    const Layout& layout,
    Language language
) -> std::expected<RawCosts, CoreError>;

} // namespace clubmoss
