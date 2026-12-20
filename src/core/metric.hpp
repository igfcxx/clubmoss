#pragma once

#include <array>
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

/// Per-language attribution of usage and movement to each finger and hand.
///
/// `finger_usage` sums character frequencies per configured finger, so all ten fingers together sum
/// to one. `finger_movement` attributes the same movement terms as `RawCosts::dis_cost` to the
/// finger and hand that execute them; its total can differ from `dis_cost` only by floating-point
/// summation order. Thumbs are included here and excluded later by per-finger veto checks.
struct UsageTotals {
    std::array<fp, FINGER_COUNT> finger_usage{};
    std::array<fp, FINGER_COUNT> finger_movement{};
    fp left_usage{};
    fp right_usage{};
    fp left_movement{};
    fp right_movement{};

    auto operator==(const UsageTotals&) const -> bool = default;
};

/// Computes usage and movement totals of `language` for an accepted layout.
///
/// @return The totals, or `InvalidLayout` when `layout` is not accepted by the problem's plan.
[[nodiscard]] auto compute_usage_totals(
    const Problem& problem,
    const Layout& layout,
    Language language
) -> std::expected<UsageTotals, CoreError>;

} // namespace clubmoss
