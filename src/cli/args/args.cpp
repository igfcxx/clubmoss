#include "cli/args/args.hpp"

#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace clubmoss::cli {

namespace {

auto invalid_arguments(std::string detail) -> CliError {
    return cli_error("invalid-arguments", std::move(detail));
}

auto invalid_search_option(std::string detail) -> CliError {
    return cli_error("invalid-search-params", std::move(detail));
}

auto parse_unsigned(const std::string_view text, const std::string_view option)
    -> std::expected<std::uint64_t, CliError> {
    if (text.empty()) {
        return std::unexpected(invalid_search_option(std::string{option} + ": expected an unsigned integer"));
    }
    std::string_view digits = text;
    if (digits.front() == '+') {
        digits.remove_prefix(1);
    }
    if (digits.empty() or digits.front() == '-') {
        return std::unexpected(invalid_search_option(std::string{option} + ": expected an unsigned integer"));
    }
    for (const char character : digits) {
        if (character < '0' or character > '9') {
            return std::unexpected(invalid_search_option(std::string{option} + ": expected an unsigned integer"));
        }
    }
    std::uint64_t value = 0;
    const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), value, 10);
    if (error != std::errc{} or end != digits.data() + digits.size()) {
        return std::unexpected(invalid_search_option(std::string{option} + ": integer is out of range"));
    }
    return value;
}

auto parse_real(const std::string_view text, const std::string_view option) -> std::expected<double, CliError> {
    if (text.empty() or text.front() == ' ' or text.front() == '\t') {
        return std::unexpected(invalid_search_option(std::string{option} + ": expected a real number"));
    }
    const std::string owned{text};
    errno = 0;
    char* end = nullptr;
    const double value = std::strtod(owned.c_str(), &end);
    if (end != owned.c_str() + owned.size() or end == owned.c_str()) {
        return std::unexpected(invalid_search_option(std::string{option} + ": expected a real number"));
    }
    return value;
}

} // anonymous namespace

auto parse_args(const int argc, char** argv) -> std::expected<ParsedArgs, CliError> {
    ParsedArgs parsed;
    std::span<char*> arguments{argv, static_cast<std::size_t>(argc > 0 ? argc : 0)};
    for (std::size_t i = 1; i < arguments.size(); ++i) {
        const std::string_view argument{arguments[i]};
        if (argument == "--help" or argument == "-h") {
            parsed.help = true;
            continue;
        }
        if (argument == "--") {
            // Xmake passes the conventional separator through to the child process.
            continue;
        }
        if (argument.size() < 2 or argument.substr(0, 2) != "--") {
            if (!argument.empty() and argument.front() == '-') {
                return std::unexpected(invalid_arguments("unknown option '" + std::string{argument} + "'"));
            }
            return std::unexpected(invalid_arguments("unexpected argument '" + std::string{argument} + "'"));
        }

        std::string_view name = argument;
        std::optional<std::string_view> inline_value;
        if (const std::size_t equals = argument.find('='); equals != std::string_view::npos) {
            name = argument.substr(0, equals);
            inline_value = argument.substr(equals + 1);
        }

        const auto take_value = [&]() -> std::expected<std::string, CliError> {
            if (inline_value.has_value()) {
                return std::string{*inline_value};
            }
            if (i + 1 >= arguments.size()) {
                return std::unexpected(invalid_arguments("option '" + std::string{name} + "' requires a value"));
            }
            ++i;
            return std::string{arguments[i]};
        };

        if (name == "--config" or name == "--features" or name == "--report") {
            auto value = take_value();
            if (not value.has_value()) {
                return std::unexpected(std::move(value.error()));
            }
            if (name == "--config") {
                parsed.config_path = std::move(*value);
            } else if (name == "--features") {
                parsed.features_path = std::move(*value);
            } else {
                parsed.report_path = std::move(*value);
            }
            continue;
        }

        if (name == "--seed" or name == "--budget" or name == "--top-k" or name == "--time-limit-ms") {
            auto value = take_value();
            if (not value.has_value()) {
                return std::unexpected(std::move(value.error()));
            }
            auto number = parse_unsigned(*value, name);
            if (not number.has_value()) {
                return std::unexpected(std::move(number.error()));
            }
            if (name == "--seed") {
                parsed.search.seed = *number;
                parsed.sources.seed = OptionSource::CommandLine;
            } else if (name == "--budget") {
                parsed.search.evaluation_budget = static_cast<uz>(*number);
                parsed.sources.evaluation_budget = OptionSource::CommandLine;
            } else if (name == "--top-k") {
                parsed.search.top_k = static_cast<uz>(*number);
                parsed.sources.top_k = OptionSource::CommandLine;
            } else {
                parsed.search.time_limit_ms = *number;
                parsed.sources.time_limit_ms = OptionSource::CommandLine;
            }
            continue;
        }

        if (name == "--flaw-penalty") {
            auto value = take_value();
            if (not value.has_value()) {
                return std::unexpected(std::move(value.error()));
            }
            auto real = parse_real(*value, name);
            if (not real.has_value()) {
                return std::unexpected(std::move(real.error()));
            }
            parsed.search.flaw_penalty = *real;
            parsed.sources.flaw_penalty = OptionSource::CommandLine;
            continue;
        }

        return std::unexpected(invalid_arguments("unknown option '" + std::string{name} + "'"));
    }

    if (parsed.help) {
        return parsed;
    }
    if (not parsed.config_path.has_value()) {
        return std::unexpected(invalid_arguments("missing required option '--config'"));
    }
    if (not parsed.features_path.has_value()) {
        return std::unexpected(invalid_arguments("missing required option '--features'"));
    }
    if (not parsed.report_path.has_value()) {
        return std::unexpected(invalid_arguments("missing required option '--report'"));
    }
    return parsed;
}

auto help_text() -> std::string_view {
    return "Clubmoss - search bilingual full-Pinyin keyboard layouts and write a TOML report\n"
           "\n"
           "Usage:\n"
           "  clubmoss --config <path> --features <path> --report <path> [options]\n"
           "\n"
           "Required:\n"
           "  --config <path>        Configuration TOML file\n"
           "  --features <path>      Bilingual feature TOML file\n"
           "  --report <path>        Report TOML destination, written atomically after a successful run\n"
           "\n"
           "Options:\n"
           "  -h, --help             Show this help and exit\n"
           "  --seed <uint64>        Search seed (default: 0)\n"
           "  --budget <uint64>      Evaluation budget (default: 4800)\n"
           "  --top-k <uint64>       Requested feasible layout count (default: 5)\n"
           "  --flaw-penalty <real>  Veto penalty used by search selection (default: 0.01)\n"
           "  --time-limit-ms <uint64>  Optional time limit in milliseconds (default: unlimited)\n"
           "\n"
           "Exit status is 0 for every completed run, including zero feasible candidates or fewer\n"
           "than K feasible candidates, and 1 for every failure. A successful run writes only the\n"
           "report; standard output stays empty.\n";
}

} // namespace clubmoss::cli
