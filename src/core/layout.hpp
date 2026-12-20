#pragma once

#include <array>
#include <compare>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <vector>

#include "core/errors.hpp"
#include "core/types.hpp"

namespace clubmoss {

struct FixedKeyDraft {
    std::int64_t pos{};
    std::string val{};
};

/// Parallel lists are sets, not pairwise bindings. Raw values may be outside the domain.
struct ZoneDraft {
    std::vector<std::int64_t> positions{};
    std::vector<std::string> values{};
};

struct LayoutDraft {
    std::vector<FixedKeyDraft> fixed_keys{};
    std::vector<ZoneDraft> zones{};
};

struct LayoutViolation {
    CoreErrorCode code{CoreErrorCode::LayoutNotAccepted};
    std::optional<uz> zone_index{};
    std::optional<KeyPos> position{};
    std::optional<KeyVal> value{};

    auto operator==(const LayoutViolation&) const -> bool = default;
};

struct Zone {
    std::vector<KeyPos> positions{};
    std::vector<KeyVal> values{};
};

/// Complete valid mapping from the 30 physical positions to the 30 key values.
class Layout {
public:
    Layout() = delete;
    Layout(const Layout&) = default;
    Layout(Layout&&) noexcept = default;
    auto operator=(const Layout&) -> Layout& = default;
    auto operator=(Layout&&) noexcept -> Layout& = default;

    /// @return A layout when `values` is a bijection over the 30 values; otherwise `nullopt`.
    [[nodiscard]] static auto from_values(std::array<KeyVal, KEY_COUNT> values) -> std::optional<Layout>;

    [[nodiscard]] static constexpr auto qwerty() noexcept -> Layout;

    [[nodiscard]] constexpr auto val_at(KeyPos pos) const noexcept -> KeyVal {
        return values_[pos.index()];
    }

    [[nodiscard]] constexpr auto pos_of(KeyVal value) const noexcept -> KeyPos {
        for (uz i = 0; i < KEY_COUNT; ++i) {
            if (values_[i] == value) {
                return KeyPos::from_index(i);
            }
        }
        return KeyPos::from_index(0);
    }

    [[nodiscard]] constexpr auto values() const noexcept -> const std::array<KeyVal, KEY_COUNT>& {
        return values_;
    }

    [[nodiscard]] auto raw_values() const noexcept -> std::array<char, KEY_COUNT>;

    auto operator<=>(const Layout&) const -> std::strong_ordering = default;

private:
    explicit constexpr Layout(std::array<KeyVal, KEY_COUNT> values) noexcept : values_(values) {}

    std::array<KeyVal, KEY_COUNT> values_;
};

/// Immutable, validated and normalized search space.
class LayoutPlan {
public:
    LayoutPlan(const LayoutPlan&) = default;
    LayoutPlan(LayoutPlan&&) noexcept = default;
    auto operator=(const LayoutPlan&) -> LayoutPlan& = default;
    auto operator=(LayoutPlan&&) noexcept -> LayoutPlan& = default;

    /// @return Normalized plan, or the first `InvalidConfig` layout error in specification order.
    [[nodiscard]] static auto build(const LayoutDraft& draft) -> std::expected<LayoutPlan, CoreError>;

    [[nodiscard]] auto fixed_keys() const noexcept -> const std::vector<Key>& {
        return fixed_keys_;
    }

    [[nodiscard]] auto zones() const noexcept -> const std::vector<Zone>& {
        return zones_;
    }

    /// @return The mutable zone holding `pos`, or `nullopt` when the position is fixed.
    [[nodiscard]] auto zone_index_of(KeyPos pos) const noexcept -> std::optional<uz>;

    /// @return The first structural mismatch, or `nullopt` when the layout respects this plan.
    [[nodiscard]] auto check(const Layout& layout) const -> std::optional<LayoutViolation>;

    [[nodiscard]] auto accepts(const Layout& layout) const -> bool;

private:
    LayoutPlan() noexcept = default;

    std::vector<Key> fixed_keys_;
    std::vector<Zone> zones_;
    std::array<std::uint8_t, KEY_COUNT> zone_of_pos_{};
};

constexpr auto Layout::qwerty() noexcept -> Layout {
    return Layout{
        {
            KeyVal::from_raw('Q'), KeyVal::from_raw('W'), KeyVal::from_raw('E'), KeyVal::from_raw('R'),
            KeyVal::from_raw('T'), KeyVal::from_raw('Y'), KeyVal::from_raw('U'), KeyVal::from_raw('I'),
            KeyVal::from_raw('O'), KeyVal::from_raw('P'), KeyVal::from_raw('A'), KeyVal::from_raw('S'),
            KeyVal::from_raw('D'), KeyVal::from_raw('F'), KeyVal::from_raw('G'), KeyVal::from_raw('H'),
            KeyVal::from_raw('J'), KeyVal::from_raw('K'), KeyVal::from_raw('L'), KeyVal::from_raw(';'),
            KeyVal::from_raw('Z'), KeyVal::from_raw('X'), KeyVal::from_raw('C'), KeyVal::from_raw('V'),
            KeyVal::from_raw('B'), KeyVal::from_raw('N'), KeyVal::from_raw('M'), KeyVal::from_raw(','),
            KeyVal::from_raw('.'), KeyVal::from_raw('/'),
        },
    };
}

} // namespace clubmoss
