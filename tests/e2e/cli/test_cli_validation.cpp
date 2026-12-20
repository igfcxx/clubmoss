#include <doctest.h>

#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "_test_cli_helpers.hpp"

namespace {

using namespace clubmoss::testing;

constexpr auto CONFIG_EXAMPLE = L"examples/minimal/config.toml";
constexpr auto FEATURES_EXAMPLE = L"examples/minimal/features.toml";

auto replace_once(std::string text, const std::string_view from, const std::string_view to) -> std::string {
    const std::size_t position = text.find(from);
    if (position == std::string::npos) {
        throw std::runtime_error("fixture marker not found");
    }
    text.replace(position, from.size(), to);
    return text;
}

auto has_identity_line(const std::string_view output, const std::string_view name) -> bool {
    const std::string prefix = std::string{name} + ": ";
    const std::size_t position = output.find(prefix);
    if (position == std::string_view::npos) {
        return false;
    }
    const std::size_t start = position + prefix.size();
    if (output.size() < start + 65 or output[start + 64] != '\n') {
        return false;
    }
    for (std::size_t i = 0; i < 64; ++i) {
        const char character = output[start + i];
        const bool digit = character >= '0' and character <= '9';
        const bool lowercase_hex = character >= 'a' and character <= 'f';
        if (not digit and not lowercase_hex) {
            return false;
        }
    }
    return true;
}

auto has_error_category(const CliResult& result, const std::string_view category) -> bool {
    const std::string prefix = "error: " + std::string{category} + ":";
    return result.exit_code == 1 and result.stderr_text.rfind(prefix, 0) == 0 and result.stdout_text.empty();
}

auto valid_arguments(const std::filesystem::path& config_path, const std::filesystem::path& features_path)
    -> std::vector<std::wstring> {
    return {L"--config", config_path.wstring(), L"--features", features_path.wstring()};
}

auto line_with_prefix(const std::string_view text, const std::string_view prefix) -> std::string {
    const std::size_t position = text.find(prefix);
    if (position == std::string_view::npos) {
        return {};
    }
    const std::size_t end = text.find('\n', position);
    return std::string{text.substr(position, end == std::string_view::npos ? end : end - position)};
}

} // anonymous namespace

TEST_SUITE("cli") {

TEST_CASE("help lists search defaults and the validation-only boundary") {
    const CliResult result = run_cli({L"--help"});

    CHECK_EQ(result.exit_code, 0);
    CHECK_EQ(result.stderr_text, "");
    CHECK_NE(result.stdout_text.find("--seed"), std::string::npos);
    CHECK_NE(result.stdout_text.find("default: 0"), std::string::npos);
    CHECK_NE(result.stdout_text.find("--budget"), std::string::npos);
    CHECK_NE(result.stdout_text.find("default: 4800"), std::string::npos);
    CHECK_NE(result.stdout_text.find("--top-k"), std::string::npos);
    CHECK_NE(result.stdout_text.find("default: 5"), std::string::npos);
    CHECK_NE(result.stdout_text.find("--flaw-penalty"), std::string::npos);
    CHECK_NE(result.stdout_text.find("default: 0.01"), std::string::npos);
    CHECK_NE(result.stdout_text.find("--time-limit-ms"), std::string::npos);
    CHECK_NE(result.stdout_text.find("default: unlimited"), std::string::npos);
    CHECK_NE(result.stdout_text.find("does not run"), std::string::npos);
}

TEST_CASE("valid inputs print content identities and never create a report") {
    TempDirectory temp;
    const auto report_path = temp.path() / L"report.toml";
    const CliResult result = run_cli({
        L"--config",
        CONFIG_EXAMPLE,
        L"--features",
        FEATURES_EXAMPLE,
        L"--report",
        report_path.wstring(),
    });

    CHECK_EQ(result.exit_code, 0);
    CHECK_EQ(result.stderr_text, "");
    CHECK_EQ(result.stdout_text.rfind("validation: ok\n", 0), 0);
    CHECK(has_identity_line(result.stdout_text, "config_sha256"));
    CHECK(has_identity_line(result.stdout_text, "features_sha256"));
    CHECK(has_identity_line(result.stdout_text, "calibration_domain_id"));
    CHECK_FALSE(std::filesystem::exists(report_path));
}

TEST_CASE("inline and separate search option values are accepted") {
    const CliResult result = run_cli({
        L"--",
        L"--config",
        CONFIG_EXAMPLE,
        L"--features=" + std::wstring{FEATURES_EXAMPLE},
        L"--seed=42",
        L"--budget",
        L"17",
        L"--top-k=2",
        L"--flaw-penalty=0.5",
        L"--time-limit-ms",
        L"1000",
    });

    CHECK_EQ(result.exit_code, 0);
    CHECK_EQ(result.stderr_text, "");
    CHECK_NE(result.stdout_text.find("validation: ok\n"), std::string::npos);
}

TEST_CASE("array-of-tables feature entries yield the same canonical domain id") {
    TempDirectory temp;
    std::string text = read_text_file(FEATURES_EXAMPLE);
    text = replace_once(
        text,
        "entries = [\n    { keys = [\"H\", \"A\", \"O\"], count = 1 },\n]",
        "[[chinese.trigram_counts.entries]]\nkeys = [\"H\", \"A\", \"O\"]\ncount = 1"
    );
    const auto features_path = temp.path() / L"features.toml";
    write_text_file(features_path, text);

    const CliResult variant = run_cli(valid_arguments(CONFIG_EXAMPLE, features_path));
    const CliResult baseline = run_cli(valid_arguments(CONFIG_EXAMPLE, FEATURES_EXAMPLE));
    CHECK_EQ(variant.exit_code, 0);
    CHECK_EQ(variant.stderr_text, "");
    CHECK_EQ(baseline.exit_code, 0);
    const std::string variant_domain = line_with_prefix(variant.stdout_text, "calibration_domain_id: ");
    const std::string baseline_domain = line_with_prefix(baseline.stdout_text, "calibration_domain_id: ");
    CHECK_FALSE(variant_domain.empty());
    CHECK_EQ(variant_domain, baseline_domain);
    CHECK_NE(
        line_with_prefix(variant.stdout_text, "features_sha256: "),
        line_with_prefix(baseline.stdout_text, "features_sha256: ")
    );
}

TEST_CASE("invalid usage fails with invalid-arguments") {
    const std::vector<std::vector<std::wstring>> cases{
        {},
        {L"--bogus"},
        {L"--config", CONFIG_EXAMPLE},
        {L"--config"},
        {L"positional"},
    };
    for (const auto& arguments : cases) {
        const CliResult result = run_cli(arguments);
        CHECK(has_error_category(result, "invalid-arguments"));
    }
}

TEST_CASE("unreadable input paths fail with input-unreadable") {
    TempDirectory temp;
    const auto missing = temp.path() / L"missing.toml";

    const CliResult missing_config = run_cli(valid_arguments(missing, FEATURES_EXAMPLE));
    CHECK(has_error_category(missing_config, "input-unreadable"));
    CHECK_NE(missing_config.stderr_text.find("config"), std::string::npos);

    const CliResult missing_features = run_cli(valid_arguments(CONFIG_EXAMPLE, missing));
    CHECK(has_error_category(missing_features, "input-unreadable"));
    CHECK_NE(missing_features.stderr_text.find("features"), std::string::npos);
}

TEST_CASE("malformed TOML fails with toml-syntax") {
    TempDirectory temp;
    const auto bad_config = temp.path() / L"bad-config.toml";
    write_text_file(bad_config, "format_version = [1\n");

    const CliResult config_result = run_cli(valid_arguments(bad_config, FEATURES_EXAMPLE));
    CHECK(has_error_category(config_result, "toml-syntax"));
    CHECK_NE(config_result.stderr_text.find("config"), std::string::npos);

    const auto bad_features = temp.path() / L"bad-features.toml";
    write_text_file(bad_features, "format_version = 1\n[chinese\n");
    const CliResult features_result = run_cli(valid_arguments(CONFIG_EXAMPLE, bad_features));
    CHECK(has_error_category(features_result, "toml-syntax"));
    CHECK_NE(features_result.stderr_text.find("features"), std::string::npos);
}

TEST_CASE("missing, extra, mistyped and wrongly sized fields fail with field-shape") {
    TempDirectory temp;
    const std::string valid_config = read_text_file(CONFIG_EXAMPLE);
    const std::string valid_features = read_text_file(FEATURES_EXAMPLE);
    const auto config_path = temp.path() / L"config.toml";
    const auto features_path = temp.path() / L"features.toml";

    struct Case {
        bool mutate_config;
        std::string text;
        std::string expected_fragment;
    };
    const std::vector<Case> cases{
        {
            true,
            replace_once(valid_config, "format_version = 1\n", "format_version = 1\nextra = true\n"),
            "extra",
        },
        {
            true,
            replace_once(valid_config, "format_version = 1\n", "format_version = 2\n"),
            "format_version",
        },
        {
            true,
            replace_once(valid_config, "population_size = 16", "population_size = 16.5"),
            "engine.population_size",
        },
        {
            true,
            replace_once(
                valid_config,
                "pain_costs = [0.0, 1.0, 2.0, 4.0, 8.0]",
                "pain_costs = [0.0, 1.0, 2.0, 4.0]"
            ),
            "metric.pain_costs",
        },
        {
            false,
            replace_once(
                valid_features,
                "[chinese.char_counts]\ntotal_occurrences = 5",
                "[chinese.char_counts]\nunexpected = 1\ntotal_occurrences = 5"
            ),
            "chinese.char_counts.unexpected",
        },
        {
            false,
            replace_once(
                valid_features,
                "[chinese.trigram_counts]\ntotal_occurrences = 1\nretained_occurrences = 1",
                "[chinese.trigram_counts]\ntotal_occurrences = 1"
            ),
            "chinese.trigram_counts.retained_occurrences",
        },
    };

    for (const Case& test_case : cases) {
        write_text_file(config_path, test_case.mutate_config ? test_case.text : valid_config);
        write_text_file(features_path, test_case.mutate_config ? valid_features : test_case.text);
        const CliResult result = run_cli(valid_arguments(config_path, features_path));
        CHECK(has_error_category(result, "field-shape"));
        CHECK_NE(result.stderr_text.find(test_case.expected_fragment), std::string::npos);
    }
}

TEST_CASE("invalid search option values fail with invalid-search-params") {
    const std::vector<std::vector<std::wstring>> cases{
        {L"--budget", L"0"},
        {L"--budget=abc"},
        {L"--top-k", L"0"},
        {L"--flaw-penalty", L"-0.01"},
        {L"--flaw-penalty=nan"},
        {L"--time-limit-ms", L"0"},
        {L"--seed", L"-1"},
    };
    for (const auto& extra : cases) {
        std::vector<std::wstring> arguments = valid_arguments(CONFIG_EXAMPLE, FEATURES_EXAMPLE);
        arguments.insert(arguments.end(), extra.begin(), extra.end());
        const CliResult result = run_cli(arguments);
        CHECK(has_error_category(result, "invalid-search-params"));
    }
}

TEST_CASE("invalid feature semantics fail with invalid-features") {
    TempDirectory temp;
    const std::string valid_config = read_text_file(CONFIG_EXAMPLE);
    const std::string valid_features = read_text_file(FEATURES_EXAMPLE);
    const auto config_path = temp.path() / L"config.toml";
    const auto features_path = temp.path() / L"features.toml";
    write_text_file(config_path, valid_config);

    const std::vector<std::pair<std::string, std::string>> cases{
        {
            replace_once(valid_features, "{ key = \",\", count = 0 },", "{ key = \",\", count = -1 },"),
            "invalid_count",
        },
        {
            replace_once(
                valid_features,
                "[chinese.pair_counts]\ntotal_occurrences = 5\nretained_occurrences = 5",
                "[chinese.pair_counts]\ntotal_occurrences = 5\nretained_occurrences = 4"
            ),
            "sum_mismatch",
        },
    };
    for (const auto& [text, expected_code] : cases) {
        write_text_file(features_path, text);
        const CliResult result = run_cli(valid_arguments(config_path, features_path));
        CHECK(has_error_category(result, "invalid-features"));
        CHECK_NE(result.stderr_text.find(expected_code), std::string::npos);
    }
}

TEST_CASE("invalid configuration semantics fail with invalid-config") {
    TempDirectory temp;
    const std::string valid_config = read_text_file(CONFIG_EXAMPLE);
    const auto config_path = temp.path() / L"config.toml";

    write_text_file(
        config_path,
        replace_once(
            valid_config,
            "pain_costs = [0.0, 1.0, 2.0, 4.0, 8.0]",
            "pain_costs = [-1.0, 1.0, 2.0, 4.0, 8.0]"
        )
    );
    const CliResult result = run_cli(valid_arguments(config_path, FEATURES_EXAMPLE));
    CHECK(has_error_category(result, "invalid-config"));
    CHECK_NE(result.stderr_text.find("metric.pain_costs[0]"), std::string::npos);
    CHECK_NE(result.stderr_text.find("out_of_range"), std::string::npos);
}

TEST_CASE("a valid layout that differs from qwerty fails with invalid-baseline") {
    TempDirectory temp;
    std::string text = read_text_file(CONFIG_EXAMPLE);
    text = replace_once(text, "{ pos = 19, val = \";\" }", "{ pos = 19, val = \",\" }");
    text = replace_once(text, "{ pos = 27, val = \",\" }", "{ pos = 27, val = \";\" }");
    const auto config_path = temp.path() / L"config.toml";
    write_text_file(config_path, text);

    const CliResult result = run_cli(valid_arguments(config_path, FEATURES_EXAMPLE));
    CHECK(has_error_category(result, "invalid-baseline"));
    CHECK_NE(result.stderr_text.find("baseline_rejected"), std::string::npos);
}

} // TEST_SUITE
