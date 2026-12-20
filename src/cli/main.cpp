#include <chrono>
#include <cstdint>
#include <exception>
#include <expected>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "cli/args/args.hpp"
#include "cli/errors.hpp"
#include "cli/io/decoders.hpp"
#include "cli/io/toml.hpp"
#include "cli/report/report.hpp"
#include "core/digest.hpp"
#include "core/errors.hpp"
#include "core/run.hpp"
#include "core/search.hpp"

namespace {

using namespace clubmoss;
using namespace clubmoss::cli;

auto print_cli_error(const CliError& error) -> void {
    std::cerr << "error: " << error.category << ": " << error.detail << "\n";
}

auto describe_core_error(const CoreError& error) -> std::string {
    std::string detail{to_string(error.code)};
    const ErrorContext& context = error.context;
    if (not context.field_path.empty()) {
        detail += " at " + context.field_path;
    }
    if (context.language.has_value()) {
        detail += *context.language == Language::Chinese ? " [language=chinese]" : " [language=english]";
    }
    if (context.table.has_value()) {
        switch (*context.table) {
            case CorpusTable::Char:
                detail += " [table=char_counts]";
                break;
            case CorpusTable::Pair:
                detail += " [table=pair_counts]";
                break;
            case CorpusTable::Bigram:
                detail += " [table=bigram_counts]";
                break;
            case CorpusTable::Trigram:
                detail += " [table=trigram_counts]";
                break;
        }
    }
    if (context.entry_index.has_value()) {
        detail += " [entry=" + std::to_string(*context.entry_index) + "]";
    }
    if (context.zone_index.has_value()) {
        detail += " [zone=" + std::to_string(*context.zone_index) + "]";
    }
    if (context.element_index.has_value()) {
        detail += " [element=" + std::to_string(*context.element_index) + "]";
    }
    if (context.position.has_value()) {
        detail += " [position=" + std::to_string(context.position->index()) + "]";
    }
    if (context.value.has_value()) {
        detail += " [value='" + std::string(1, context.value->raw()) + "']";
    }
    if (context.slot.has_value()) {
        detail += " [slot=" + std::to_string(context.slot->index()) + "]";
    }
    return detail;
}

auto print_core_error(const CoreError& error) -> void {
    std::cerr << "error: " << to_string(error.category) << ": " << describe_core_error(error) << "\n";
}

auto print_internal_error(const std::string_view detail) -> void {
    std::cerr << "error: internal-error: " << detail << "\n";
}

#ifdef _WIN32

auto utf8_from_wide(const std::wstring_view wide) -> std::expected<std::string, CliError> {
    if (wide.empty()) {
        return std::string{};
    }
    if (wide.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        return std::unexpected(cli_error("invalid-arguments", "command-line argument is too long"));
    }
    const int wide_length = static_cast<int>(wide.size());
    const int length = WideCharToMultiByte(
        CP_UTF8,
        WC_ERR_INVALID_CHARS,
        wide.data(),
        wide_length,
        nullptr,
        0,
        nullptr,
        nullptr
    );
    if (length <= 0) {
        return std::unexpected(cli_error("invalid-arguments", "command-line argument is not valid Unicode"));
    }
    std::string utf8(static_cast<std::size_t>(length), '\0');
    if (WideCharToMultiByte(
            CP_UTF8,
            WC_ERR_INVALID_CHARS,
            wide.data(),
            wide_length,
            utf8.data(),
            length,
            nullptr,
            nullptr
        ) != length) {
        return std::unexpected(cli_error("invalid-arguments", "command-line argument is not valid Unicode"));
    }
    return utf8;
}

#endif

/// Converts a UTF-8 CLI path (as recorded in the report) into a native filesystem path.
auto path_from_utf8(const std::string& text) -> std::filesystem::path {
#ifdef _WIN32
    if (text.empty()) {
        return {};
    }
    if (text.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        throw std::runtime_error("path argument is too long");
    }
    const int utf8_length = static_cast<int>(text.size());
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), utf8_length, nullptr, 0);
    if (length <= 0) {
        throw std::runtime_error("path argument is not valid UTF-8");
    }
    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), utf8_length, wide.data(), length) != length) {
        throw std::runtime_error("path argument is not valid UTF-8");
    }
    return std::filesystem::path{wide};
#else
    return std::filesystem::path{text};
#endif
}

auto read_file(const std::string& path, const std::string_view role) -> std::expected<std::string, CliError> {
    std::ifstream input(path_from_utf8(path), std::ios::binary);
    if (not input) {
        return std::unexpected(cli_error(
            "input-unreadable",
            "cannot read " + std::string{role} + " file '" + path + "'"
        ));
    }
    std::ostringstream contents;
    contents << input.rdbuf();
    if (input.bad()) {
        return std::unexpected(cli_error(
            "input-unreadable",
            "failed while reading " + std::string{role} + " file '" + path + "'"
        ));
    }
    return contents.str();
}

auto make_search_hooks(const SearchParams& params) -> RunHooks {
    RunHooks hooks{};
    if (params.time_limit_ms.has_value()) {
        hooks.monotonic_clock_ms = []() -> fp {
            const auto elapsed = std::chrono::steady_clock::now().time_since_epoch();
            return std::chrono::duration_cast<std::chrono::duration<fp, std::milli>>(elapsed).count();
        };
    }
    return hooks;
}

auto report_path(const ParsedArgs& args) -> std::filesystem::path {
    return path_from_utf8(*args.report_path);
}

auto run(const ParsedArgs& args, const std::chrono::steady_clock::time_point start) -> int {
    if (auto valid = validate_search_params(args.search); not valid.has_value()) {
        print_core_error(valid.error());
        return 1;
    }

    const std::string& config_path = *args.config_path;
    const std::string& features_path = *args.features_path;
    auto config_text = read_file(config_path, "config");
    if (not config_text.has_value()) {
        print_cli_error(config_text.error());
        return 1;
    }
    auto features_text = read_file(features_path, "features");
    if (not features_text.has_value()) {
        print_cli_error(features_text.error());
        return 1;
    }

    const Digest256 config_digest = sha256(std::string_view{*config_text});
    const Digest256 features_digest = sha256(std::string_view{*features_text});

    auto config_document = parse_toml(*config_text);
    if (not config_document.has_value()) {
        print_cli_error(cli_error(
            "toml-syntax",
            "config file '" + config_path + "' line " + std::to_string(config_document.error().line)
                + ", column " + std::to_string(config_document.error().column) + ": "
                + config_document.error().detail
        ));
        return 1;
    }
    auto features_document = parse_toml(*features_text);
    if (not features_document.has_value()) {
        print_cli_error(cli_error(
            "toml-syntax",
            "features file '" + features_path + "' line " + std::to_string(features_document.error().line)
                + ", column " + std::to_string(features_document.error().column) + ": "
                + features_document.error().detail
        ));
        return 1;
    }

    auto config_draft = decode_config(*config_document);
    if (not config_draft.has_value()) {
        print_cli_error(config_draft.error());
        return 1;
    }
    auto features_draft = decode_features(*features_document);
    if (not features_draft.has_value()) {
        print_cli_error(features_draft.error());
        return 1;
    }

    RunRequest request{
        .features = std::move(*features_draft),
        .config = std::move(*config_draft),
        .params = args.search,
    };
    auto result = clubmoss::run(request, make_search_hooks(request.params));
    if (not result.has_value()) {
        print_core_error(result.error());
        return 1;
    }

    ReportContext context{
        .config_path = config_path,
        .features_path = features_path,
        .config_sha256 = config_digest,
        .features_sha256 = features_digest,
        .sources = args.sources,
    };
    const ReportDocument document = build_report(*result, context);
    auto written = write_report_atomically(report_path(args), document, start);
    if (not written.has_value()) {
        print_cli_error(written.error());
        return 1;
    }
    return 0;
}

auto entry_point(int argc, char** argv, const std::chrono::steady_clock::time_point start) -> int {
    std::ios::sync_with_stdio(false);
    try {
        auto parsed = parse_args(argc, argv);
        if (not parsed.has_value()) {
            print_cli_error(parsed.error());
            return 1;
        }
        if (parsed->help) {
            std::cout << help_text();
            return 0;
        }
        return run(*parsed, start);
    } catch (const std::exception& exception) {
        print_internal_error(exception.what());
        return 1;
    } catch (...) {
        print_internal_error("unknown exception");
        return 1;
    }
}

} // anonymous namespace

#ifdef _WIN32

auto wmain(int argc, wchar_t** argv) -> int {
    const auto start = std::chrono::steady_clock::now();
    try {
        std::vector<std::string> arguments;
        arguments.reserve(argc > 0 ? static_cast<std::size_t>(argc) : 0);
        for (int index = 0; index < argc; ++index) {
            const wchar_t* wide = argv[index] != nullptr ? argv[index] : L"";
            auto converted = utf8_from_wide(wide);
            if (not converted.has_value()) {
                print_cli_error(converted.error());
                return 1;
            }
            arguments.push_back(std::move(*converted));
        }
        std::vector<char*> pointers;
        pointers.reserve(arguments.size());
        for (std::string& argument : arguments) {
            pointers.push_back(argument.data());
        }
        return entry_point(static_cast<int>(pointers.size()), pointers.data(), start);
    } catch (const std::exception& exception) {
        print_internal_error(exception.what());
        return 1;
    } catch (...) {
        print_internal_error("unknown exception");
        return 1;
    }
}

#else

auto main(int argc, char** argv) -> int {
    const auto start = std::chrono::steady_clock::now();
    return entry_point(argc, argv, start);
}

#endif
