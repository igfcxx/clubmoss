#pragma once

#include <expected>
#include <optional>
#include <string>
#include <string_view>

#include "cli/errors.hpp"
#include "core/search.hpp"

namespace clubmoss::cli {

struct ParsedArgs {
    std::optional<std::string> config_path;
    std::optional<std::string> features_path;
    std::optional<std::string> report_path;
    SearchParams search{};
    bool help{false};
};

/// Parses public command-line options without touching the filesystem.
[[nodiscard]] auto parse_args(int argc, char** argv) -> std::expected<ParsedArgs, CliError>;

[[nodiscard]] auto help_text() -> std::string_view;

} // namespace clubmoss::cli
