#pragma once

#include <doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cli/io/toml.hpp"
#include "_test_cli_helpers.hpp"

namespace clubmoss::testing {

using cli::TomlArray;
using cli::TomlTable;
using cli::TomlValue;

inline auto parse_report(const std::string& text) -> TomlTable {
    auto parsed = cli::parse_toml(text);
    if (not parsed.has_value()) {
        throw std::runtime_error(
            "report is not valid TOML: line " + std::to_string(parsed.error().line) + " column "
            + std::to_string(parsed.error().column) + ": " + parsed.error().detail
        );
    }
    return std::move(*parsed);
}

inline auto as_table(const TomlValue& value, const std::string_view where = {}) -> const TomlTable& {
    const auto* table = std::get_if<TomlTable>(&value.data);
    if (table == nullptr) {
        throw std::runtime_error("expected a TOML table at " + std::string{where});
    }
    return *table;
}

inline auto as_array(const TomlValue& value, const std::string_view where = {}) -> const TomlArray& {
    const auto* array = std::get_if<TomlArray>(&value.data);
    if (array == nullptr) {
        throw std::runtime_error("expected a TOML array at " + std::string{where});
    }
    return *array;
}

inline auto as_string(const TomlValue& value, const std::string_view where = {}) -> std::string {
    const auto* text = std::get_if<std::string>(&value.data);
    if (text == nullptr) {
        throw std::runtime_error("expected a TOML string at " + std::string{where});
    }
    return *text;
}

inline auto as_bool(const TomlValue& value, const std::string_view where = {}) -> bool {
    const auto* boolean = std::get_if<bool>(&value.data);
    if (boolean == nullptr) {
        throw std::runtime_error("expected a TOML boolean at " + std::string{where});
    }
    return *boolean;
}

inline auto as_int(const TomlValue& value, const std::string_view where = {}) -> std::int64_t {
    const auto* integer = std::get_if<std::int64_t>(&value.data);
    if (integer == nullptr) {
        throw std::runtime_error("expected a TOML integer at " + std::string{where});
    }
    return *integer;
}

inline auto as_real(const TomlValue& value, const std::string_view where = {}) -> double {
    if (const auto* real = std::get_if<double>(&value.data); real != nullptr) {
        return *real;
    }
    if (const auto* integer = std::get_if<std::int64_t>(&value.data); integer != nullptr) {
        return static_cast<double>(*integer);
    }
    throw std::runtime_error("expected a TOML number at " + std::string{where});
}

inline auto member(const TomlTable& table, const std::string_view key) -> const TomlValue& {
    const auto iterator = table.find(std::string{key});
    if (iterator == table.end()) {
        throw std::runtime_error("missing TOML key '" + std::string{key} + "'");
    }
    return iterator->second;
}

inline auto has_member(const TomlTable& table, const std::string_view key) -> bool {
    return table.contains(std::string{key});
}

inline auto sub_table(const TomlTable& table, const std::string_view key) -> const TomlTable& {
    return as_table(member(table, key), key);
}

inline auto get_int(const TomlTable& table, const std::string_view key) -> std::int64_t {
    return as_int(member(table, key), key);
}

inline auto get_real(const TomlTable& table, const std::string_view key) -> double {
    return as_real(member(table, key), key);
}

inline auto get_bool(const TomlTable& table, const std::string_view key) -> bool {
    return as_bool(member(table, key), key);
}

inline auto get_string(const TomlTable& table, const std::string_view key) -> std::string {
    return as_string(member(table, key), key);
}

inline auto get_array(const TomlTable& table, const std::string_view key) -> const TomlArray& {
    return as_array(member(table, key), key);
}

inline auto get_reals(const TomlTable& table, const std::string_view key) -> std::vector<double> {
    std::vector<double> values;
    for (const TomlValue& value : get_array(table, key)) {
        values.push_back(as_real(value, key));
    }
    return values;
}

inline auto get_ints(const TomlTable& table, const std::string_view key) -> std::vector<std::int64_t> {
    std::vector<std::int64_t> values;
    for (const TomlValue& value : get_array(table, key)) {
        values.push_back(as_int(value, key));
    }
    return values;
}

inline auto expect_in_order(
    const std::string& text,
    std::size_t& cursor,
    const std::string_view needle
) -> std::size_t {
    const std::size_t position = text.find(needle, cursor);
    if (position == std::string::npos) {
        throw std::runtime_error("missing or out-of-order report text: " + std::string{needle});
    }
    cursor = position + needle.size();
    return position;
}

inline auto replace_once(std::string text, const std::string_view from, const std::string_view to) -> std::string {
    const std::size_t position = text.find(from);
    if (position == std::string::npos) {
        throw std::runtime_error("fixture marker not found: " + std::string{from});
    }
    text.replace(position, from.size(), to);
    return text;
}

inline auto qwerty_values() -> const std::array<std::string, 30>& {
    static const std::array<std::string, 30> values{
        "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P",
        "A", "S", "D", "F", "G", "H", "J", "K", "L", ";",
        "Z", "X", "C", "V", "B", "N", "M", ",", ".", "/",
    };
    return values;
}

inline auto qwerty_layout_string() -> std::string {
    std::string text;
    for (const std::string& value : qwerty_values()) {
        text += value;
    }
    return text;
}

inline auto layout_string(const TomlTable& block) -> std::string {
    std::string text;
    for (const TomlValue& value : get_array(block, "layout")) {
        text += as_string(value, "layout");
    }
    return text;
}

inline auto relaxed_limits_config(std::string text) -> std::string {
    constexpr std::string_view original_use =
        "finger_use_limits = [0.12, 0.16, 0.25, 0.25, 100.0, 100.0, 0.25, 0.25, 0.16, 0.12]";
    constexpr std::string_view original_mov =
        "finger_mov_limits = [0.12, 0.16, 0.25, 0.25, 100.0, 100.0, 0.25, 0.25, 0.16, 0.12]";
    text = replace_once(
        std::move(text),
        original_use,
        "finger_use_limits = [1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0]"
    );
    text = replace_once(
        std::move(text),
        original_mov,
        "finger_mov_limits = [1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0]"
    );
    text = replace_once(std::move(text), "hand_use_imbalance_limit = 0.025", "hand_use_imbalance_limit = 0.5");
    return replace_once(std::move(text), "hand_mov_imbalance_limit = 0.050", "hand_mov_imbalance_limit = 0.5");
}

inline auto zero_feasible_config(std::string text) -> std::string {
    text = relaxed_limits_config(std::move(text));
    return replace_once(
        std::move(text),
        "finger_use_limits = [1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0]",
        "finger_use_limits = [0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0]"
    );
}

/// Rebuilds the `[layout]` section as one mutable zone plus fixed QWERTY keys everywhere else.
inline auto single_zone_config(
    std::string text,
    const std::vector<int>& zone_positions,
    const std::vector<std::string>& zone_values
) -> std::string {
    const std::size_t layout_start = text.find("[layout]\n");
    const std::size_t metric_start = text.find("\n[metric]\n");
    if (layout_start == std::string::npos or metric_start == std::string::npos or metric_start < layout_start) {
        throw std::runtime_error("fixture layout section markers not found");
    }

    const std::array<std::string, 30>& values = qwerty_values();
    std::string section = "[layout]\nfixed_keys = [\n";
    for (int position = 0; position < 30; ++position) {
        if (std::ranges::find(zone_positions, position) != zone_positions.end()) {
            continue;
        }
        section += "    { pos = " + std::to_string(position) + ", val = \"" + values[position] + "\" },\n";
    }
    section += "]\nmutable_zones = [\n    { positions = [";
    for (std::size_t index = 0; index < zone_positions.size(); ++index) {
        if (index > 0) {
            section += ", ";
        }
        section += std::to_string(zone_positions[index]);
    }
    section += "], values = [";
    for (std::size_t index = 0; index < zone_values.size(); ++index) {
        if (index > 0) {
            section += ", ";
        }
        section += "\"" + zone_values[index] + "\"";
    }
    section += "] },\n]\n";
    text.replace(layout_start, metric_start + 1 - layout_start, section);
    return text;
}

inline auto report_without_timing(std::string_view text) -> std::string {
    std::istringstream input{std::string{text}};
    std::string line;
    std::string result;
    while (std::getline(input, line)) {
        const std::size_t equals = line.find(" = ");
        if (equals != std::string::npos) {
            const std::string_view key{line.data(), equals};
            if (key.ends_with("_ms")) {
                continue;
            }
        }
        result += line;
        result += "\n";
    }
    return result;
}

inline auto report_without_keys(std::string_view text, const std::vector<std::string_view>& keys) -> std::string {
    std::istringstream input{std::string{text}};
    std::string line;
    std::string result;
    while (std::getline(input, line)) {
        bool omit = false;
        for (const std::string_view key : keys) {
            if (line.starts_with(std::string{key} + " = ")) {
                omit = true;
                break;
            }
        }
        if (not omit) {
            result += line;
            result += "\n";
        }
    }
    return result;
}

inline auto directory_names(const std::filesystem::path& directory) -> std::vector<std::string> {
    std::vector<std::string> names;
    for (const auto& entry : std::filesystem::directory_iterator{directory}) {
        names.push_back(entry.path().filename().string());
    }
    std::ranges::sort(names);
    return names;
}

} // namespace clubmoss::testing
