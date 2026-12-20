#include "core/layout.hpp"

#include <algorithm>
#include <array>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>

namespace clubmoss {

namespace {

constexpr std::uint8_t FIXED_SENTINEL = 0xFF;

struct DecodedFixedKey {
    Key key;
};

struct DecodedZone {
    Zone zone;
    uz min_position;
};

auto make_layout_error(
    const CoreErrorCode code,
    std::string field_path,
    const std::optional<uz> zone_index = std::nullopt,
    const std::optional<uz> entry_index = std::nullopt,
    const std::optional<uz> element_index = std::nullopt,
    const std::optional<KeyPos> position = std::nullopt,
    const std::optional<KeyVal> value = std::nullopt
) -> CoreError {
    return CoreError{
        .category = CoreErrorCategory::InvalidConfig,
        .code = code,
        .context =
            ErrorContext{
                .field_path = std::move(field_path),
                .entry_index = entry_index,
                .zone_index = zone_index,
                .element_index = element_index,
                .position = position,
                .value = value,
            },
    };
}

auto zone_field(const uz zone_index, const std::string_view member) -> std::string {
    return "layout.mutable_zones[" + std::to_string(zone_index) + "]." + std::string{member};
}

auto zone_element_field(
    const uz zone_index,
    const std::string_view member,
    const uz element_index
) -> std::string {
    return "layout.mutable_zones[" + std::to_string(zone_index) + "]." + std::string{member} + "["
           + std::to_string(element_index) + "]";
}

auto fixed_element_field(const uz entry_index, const std::string_view member) -> std::string {
    return "layout.fixed_keys[" + std::to_string(entry_index) + "]." + std::string{member};
}

auto key_value_ascii_index(const KeyVal value) -> uz {
    return static_cast<uz>(static_cast<unsigned char>(value.raw()));
}

} // anonymous namespace

auto Layout::from_values(std::array<KeyVal, KEY_COUNT> values) -> std::optional<Layout> {
    std::array<bool, 128> seen{};
    for (const KeyVal value : values) {
        const uz index = key_value_ascii_index(value);
        if (index >= seen.size() or seen[index]) {
            return std::nullopt;
        }
        seen[index] = true;
    }
    return Layout{std::move(values)};
}

auto Layout::raw_values() const noexcept -> std::array<char, KEY_COUNT> {
    std::array<char, KEY_COUNT> result{};
    for (uz i = 0; i < KEY_COUNT; ++i) {
        result[i] = values_[i].raw();
    }
    return result;
}

auto LayoutPlan::build(const LayoutDraft& draft) -> std::expected<LayoutPlan, CoreError> {
    // Shape errors take precedence over domain and occupancy errors, and each shape rule is
    // checked across every zone before the next rule begins.
    for (uz zone_index = 0; zone_index < draft.zones.size(); ++zone_index) {
        const ZoneDraft& zone = draft.zones[zone_index];
        if (zone.positions.empty()) {
            return std::unexpected(make_layout_error(
                CoreErrorCode::EmptyZone,
                zone_field(zone_index, "positions"),
                zone_index
            ));
        }
    }
    for (uz zone_index = 0; zone_index < draft.zones.size(); ++zone_index) {
        const ZoneDraft& zone = draft.zones[zone_index];
        if (zone.positions.size() == 1) {
            return std::unexpected(make_layout_error(
                CoreErrorCode::SingletonZone,
                zone_field(zone_index, "positions"),
                zone_index
            ));
        }
    }
    for (uz zone_index = 0; zone_index < draft.zones.size(); ++zone_index) {
        const ZoneDraft& zone = draft.zones[zone_index];
        if (zone.positions.size() != zone.values.size()) {
            return std::unexpected(make_layout_error(
                CoreErrorCode::ZoneSetMismatch,
                zone_field(zone_index, "positions"),
                zone_index
            ));
        }
    }

    std::vector<DecodedFixedKey> fixed_keys;
    fixed_keys.reserve(draft.fixed_keys.size());
    std::vector<DecodedZone> zones;
    zones.reserve(draft.zones.size());

    for (uz entry_index = 0; entry_index < draft.fixed_keys.size(); ++entry_index) {
        const FixedKeyDraft& raw_key = draft.fixed_keys[entry_index];
        const auto position = KeyPos::of(raw_key.pos);
        if (not position.has_value()) {
            return std::unexpected(make_layout_error(
                CoreErrorCode::InvalidKeyPosition,
                fixed_element_field(entry_index, "pos"),
                std::nullopt,
                entry_index
            ));
        }
        const auto value = raw_key.val.size() == 1 ? KeyVal::of(raw_key.val.front()) : std::nullopt;
        if (not value.has_value()) {
            return std::unexpected(make_layout_error(
                CoreErrorCode::InvalidKeyValue,
                fixed_element_field(entry_index, "val"),
                std::nullopt,
                entry_index
            ));
        }
        fixed_keys.push_back(DecodedFixedKey{.key = Key{.pos = *position, .val = *value}});
    }

    for (uz zone_index = 0; zone_index < draft.zones.size(); ++zone_index) {
        const ZoneDraft& raw_zone = draft.zones[zone_index];
        Zone zone;
        zone.positions.reserve(raw_zone.positions.size());
        zone.values.reserve(raw_zone.values.size());

        for (uz element_index = 0; element_index < raw_zone.positions.size(); ++element_index) {
            const auto position = KeyPos::of(raw_zone.positions[element_index]);
            if (not position.has_value()) {
                return std::unexpected(make_layout_error(
                    CoreErrorCode::InvalidKeyPosition,
                    zone_element_field(zone_index, "positions", element_index),
                    zone_index,
                    std::nullopt,
                    element_index
                ));
            }
            zone.positions.push_back(*position);
        }

        for (uz element_index = 0; element_index < raw_zone.values.size(); ++element_index) {
            const std::string& raw_value = raw_zone.values[element_index];
            const auto value = raw_value.size() == 1 ? KeyVal::of(raw_value.front()) : std::nullopt;
            if (not value.has_value()) {
                return std::unexpected(make_layout_error(
                    CoreErrorCode::InvalidKeyValue,
                    zone_element_field(zone_index, "values", element_index),
                    zone_index,
                    std::nullopt,
                    element_index
                ));
            }
            zone.values.push_back(*value);
        }

        zones.push_back(DecodedZone{.zone = std::move(zone), .min_position = 0});
    }

    std::array<bool, KEY_COUNT> used_positions{};
    std::array<bool, 128> used_values{};

    // Duplicate positions take precedence over duplicate values across fixed keys and zones.
    for (uz entry_index = 0; entry_index < fixed_keys.size(); ++entry_index) {
        const KeyPos position = fixed_keys[entry_index].key.pos;
        if (used_positions[position.index()]) {
            return std::unexpected(make_layout_error(
                CoreErrorCode::DuplicateKeyPos,
                fixed_element_field(entry_index, "pos"),
                std::nullopt,
                entry_index,
                std::nullopt,
                position
            ));
        }
        used_positions[position.index()] = true;
    }
    for (uz zone_index = 0; zone_index < zones.size(); ++zone_index) {
        const std::vector<KeyPos>& positions = zones[zone_index].zone.positions;
        for (uz element_index = 0; element_index < positions.size(); ++element_index) {
            if (used_positions[positions[element_index].index()]) {
                return std::unexpected(make_layout_error(
                    CoreErrorCode::DuplicateKeyPos,
                    zone_element_field(zone_index, "positions", element_index),
                    zone_index,
                    std::nullopt,
                    element_index,
                    positions[element_index]
                ));
            }
            used_positions[positions[element_index].index()] = true;
        }
    }

    for (uz entry_index = 0; entry_index < fixed_keys.size(); ++entry_index) {
        const KeyVal value = fixed_keys[entry_index].key.val;
        const uz value_index = key_value_ascii_index(value);
        if (used_values[value_index]) {
            return std::unexpected(make_layout_error(
                CoreErrorCode::DuplicateKeyVal,
                fixed_element_field(entry_index, "val"),
                std::nullopt,
                entry_index,
                std::nullopt,
                std::nullopt,
                value
            ));
        }
        used_values[value_index] = true;
    }
    for (uz zone_index = 0; zone_index < zones.size(); ++zone_index) {
        const std::vector<KeyVal>& values = zones[zone_index].zone.values;
        for (uz element_index = 0; element_index < values.size(); ++element_index) {
            const KeyVal value = values[element_index];
            const uz value_index = key_value_ascii_index(value);
            if (used_values[value_index]) {
                return std::unexpected(make_layout_error(
                    CoreErrorCode::DuplicateKeyVal,
                    zone_element_field(zone_index, "values", element_index),
                    zone_index,
                    std::nullopt,
                    element_index,
                    std::nullopt,
                    value
                ));
            }
            used_values[value_index] = true;
        }
    }

    // Coverage is checked by position first, then by value in ASCII order.
    for (uz index = 0; index < KEY_COUNT; ++index) {
        if (not used_positions[index]) {
            return std::unexpected(make_layout_error(
                CoreErrorCode::IncompleteCoverage,
                "layout",
                std::nullopt,
                std::nullopt,
                std::nullopt,
                KeyPos::from_index(index)
            ));
        }
    }
    for (const KeyVal value : KeyVal::all()) {
        if (not used_values[key_value_ascii_index(value)]) {
            return std::unexpected(make_layout_error(
                CoreErrorCode::IncompleteCoverage,
                "layout",
                std::nullopt,
                std::nullopt,
                std::nullopt,
                std::nullopt,
                value
            ));
        }
    }

    for (DecodedZone& decoded : zones) {
        std::ranges::sort(decoded.zone.positions);
        std::ranges::sort(decoded.zone.values);
        decoded.min_position = decoded.zone.positions.front().index();
    }
    std::ranges::sort(fixed_keys, [](const DecodedFixedKey& left, const DecodedFixedKey& right) {
        return left.key.pos < right.key.pos;
    });
    std::ranges::sort(zones, [](const DecodedZone& left, const DecodedZone& right) {
        return left.min_position < right.min_position;
    });

    LayoutPlan plan;
    plan.fixed_keys_.reserve(fixed_keys.size());
    for (const DecodedFixedKey& entry : fixed_keys) {
        plan.fixed_keys_.push_back(entry.key);
    }
    plan.zone_of_pos_.fill(FIXED_SENTINEL);
    plan.zones_.reserve(zones.size());
    for (uz zone_index = 0; zone_index < zones.size(); ++zone_index) {
        for (const KeyPos position : zones[zone_index].zone.positions) {
            plan.zone_of_pos_[position.index()] = static_cast<std::uint8_t>(zone_index);
        }
        plan.zones_.push_back(std::move(zones[zone_index].zone));
    }
    return plan;
}

auto LayoutPlan::zone_index_of(const KeyPos pos) const noexcept -> std::optional<uz> {
    const std::uint8_t zone = zone_of_pos_[pos.index()];
    if (zone == FIXED_SENTINEL) {
        return std::nullopt;
    }
    return static_cast<uz>(zone);
}

auto LayoutPlan::check(const Layout& layout) const -> std::optional<LayoutViolation> {
    for (const Key& fixed : fixed_keys_) {
        const KeyVal actual = layout.val_at(fixed.pos);
        if (actual != fixed.val) {
            return LayoutViolation{
                .code = CoreErrorCode::FixedKeyMismatch,
                .zone_index = std::nullopt,
                .position = fixed.pos,
                .value = actual,
            };
        }
    }

    for (uz zone_index = 0; zone_index < zones_.size(); ++zone_index) {
        const Zone& zone = zones_[zone_index];
        for (const KeyPos position : zone.positions) {
            const KeyVal actual = layout.val_at(position);
            if (std::ranges::find(zone.values, actual) == zone.values.end()) {
                return LayoutViolation{
                    .code = CoreErrorCode::ZoneValueMismatch,
                    .zone_index = zone_index,
                    .position = position,
                    .value = actual,
                };
            }
        }
    }
    return std::nullopt;
}

auto LayoutPlan::accepts(const Layout& layout) const -> bool {
    return not check(layout).has_value();
}

} // namespace clubmoss
