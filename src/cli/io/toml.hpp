#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <map>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace clubmoss::cli {

struct TomlValue;

using TomlArray = std::vector<TomlValue>;
using TomlTable = std::map<std::string, TomlValue>;

struct TomlValue {
    using Storage = std::variant<std::int64_t, double, bool, std::string, TomlArray, TomlTable>;

    TomlValue() : data{std::int64_t{0}} {}

    template <typename T>
    explicit TomlValue(T value) : data{std::move(value)} {}

    Storage data;
};

struct TomlParseError {
    std::size_t line{};
    std::size_t column{};
    std::string detail;
};

/// Parses the TOML subset used by Clubmoss inputs: tables, arrays of tables, dotted keys,
/// inline tables, arrays, strings, integers, floats and booleans.
[[nodiscard]] auto parse_toml(std::string_view text) -> std::expected<TomlTable, TomlParseError>;

} // namespace clubmoss::cli
