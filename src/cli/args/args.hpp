#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>

#include "cli/errors.hpp"
#include "core/search.hpp"

namespace clubmoss::cli {

/// Whether a search option came from the public default or from an explicit command-line value.
enum class OptionSource : std::uint8_t {
    Default = 0,
    CommandLine,
};

struct SearchOptionSources {
    OptionSource seed{OptionSource::Default};
    OptionSource evaluation_budget{OptionSource::Default};
    OptionSource top_k{OptionSource::Default};
    OptionSource flaw_penalty{OptionSource::Default};
    OptionSource time_limit_ms{OptionSource::Default};
};

struct ParsedArgs {
    std::optional<std::string> config_path;
    std::optional<std::string> features_path;
    std::optional<std::string> report_path;
    SearchParams search{};
    SearchOptionSources sources{};
    bool help{false};
};

/// Parses public command-line options without touching the filesystem.
[[nodiscard]] auto parse_args(int argc, char** argv) -> std::expected<ParsedArgs, CliError>;

[[nodiscard]] auto help_text() -> std::string_view;

} // namespace clubmoss::cli
