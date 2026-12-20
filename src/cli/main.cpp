#include <cstdint>
#include <exception>
#include <expected>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>

#include "cli/args/args.hpp"
#include "cli/errors.hpp"
#include "cli/io/decoders.hpp"
#include "cli/io/toml.hpp"
#include "core/digest.hpp"
#include "core/errors.hpp"
#include "core/problem.hpp"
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

auto read_file(const std::string& path, const std::string_view role) -> std::expected<std::string, CliError> {
    std::ifstream input(path, std::ios::binary);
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

auto run(const ParsedArgs& args) -> int {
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

    auto problem = build_problem(*features_draft, *config_draft);
    if (not problem.has_value()) {
        print_core_error(problem.error());
        return 1;
    }

    std::cout << "validation: ok\n";
    std::cout << "config_sha256: " << config_digest.to_hex() << "\n";
    std::cout << "features_sha256: " << features_digest.to_hex() << "\n";
    std::cout << "calibration_domain_id: " << problem->calibration_domain_id().to_hex() << "\n";
    return 0;
}

} // anonymous namespace

auto main(int argc, char** argv) -> int {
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
        return run(*parsed);
    } catch (const std::exception& exception) {
        std::cerr << "error: internal-error: " << exception.what() << "\n";
        return 1;
    } catch (...) {
        std::cerr << "error: internal-error: unknown exception\n";
        return 1;
    }
}
