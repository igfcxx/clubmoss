#include <doctest.h>

#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "_test_cli_helpers.hpp"
#include "_test_report_helpers.hpp"

namespace {

using namespace clubmoss::testing;

constexpr auto CONFIG_EXAMPLE = L"examples/minimal/config.toml";
constexpr auto FEATURES_EXAMPLE = L"examples/minimal/features.toml";

auto has_error_category(const CliResult& result, std::string_view category) -> bool {
    const std::string prefix = "error: " + std::string{category} + ":";
    return result.exit_code == 1 and result.stderr_text.rfind(prefix, 0) == 0 and result.stdout_text.empty();
}

auto arguments_with_report(
    const std::filesystem::path& config_path,
    const std::filesystem::path& features_path,
    const std::filesystem::path& report_path
) -> std::vector<std::wstring> {
    return {
        L"--config",
        config_path.wstring(),
        L"--features",
        features_path.wstring(),
        L"--report",
        report_path.wstring(),
    };
}

auto append_options(std::vector<std::wstring> arguments, const std::vector<std::wstring>& extra)
    -> std::vector<std::wstring> {
    arguments.insert(arguments.end(), extra.begin(), extra.end());
    return arguments;
}

auto write_two_layout_fixture(const std::filesystem::path& directory) -> std::filesystem::path {
    const std::string config = relaxed_limits_config(single_zone_config(
        read_text_file(CONFIG_EXAMPLE),
        {20, 21},
        {"Z", "X"}
    ));
    const std::filesystem::path path = directory / L"enumerable-config.toml";
    write_text_file(path, config);
    return path;
}

} // anonymous namespace

TEST_SUITE("cli") {

    TEST_CASE("help lists every option default and the report requirement") {
        const CliResult result = run_cli({L"--help"});

        CHECK_EQ(result.exit_code, 0);
        CHECK_EQ(result.stderr_text, "");
        CHECK_NE(result.stdout_text.find("--config"), std::string::npos);
        CHECK_NE(result.stdout_text.find("--features"), std::string::npos);
        CHECK_NE(result.stdout_text.find("--report"), std::string::npos);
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
        CHECK_NE(result.stdout_text.find("atomically"), std::string::npos);
        CHECK_EQ(result.stdout_text.find("does not run"), std::string::npos);
    }

    TEST_CASE("invalid usage fails with invalid-arguments") {
        TempDirectory temp;
        const auto report_path = temp.path() / L"report.toml";
        const std::vector<std::vector<std::wstring>> cases{
            {},
            {L"--bogus"},
            {L"--config", CONFIG_EXAMPLE},
            {L"--config", CONFIG_EXAMPLE, L"--features", FEATURES_EXAMPLE},
            {L"--config"},
            {L"--report"},
            {L"positional"},
            {L"--config", CONFIG_EXAMPLE, L"--features", FEATURES_EXAMPLE, L"--report"},
        };
        for (const auto& arguments : cases) {
            const CliResult result = run_cli(arguments);
            CHECK(has_error_category(result, "invalid-arguments"));
        }
        CHECK_FALSE(std::filesystem::exists(report_path));

        const CliResult missing_report = run_cli(
            {L"--config", CONFIG_EXAMPLE, L"--features", FEATURES_EXAMPLE}
        );
        CHECK(has_error_category(missing_report, "invalid-arguments"));
        CHECK_NE(missing_report.stderr_text.find("--report"), std::string::npos);
    }

    TEST_CASE("unreadable input paths fail with input-unreadable and preserve an existing report") {
        TempDirectory temp;
        const auto missing = temp.path() / L"missing.toml";
        const auto report_path = temp.path() / L"report.toml";
        constexpr std::string_view sentinel = "format_version = 1\n# existing report\n";
        write_text_file(report_path, sentinel);

        const CliResult missing_config = run_cli(arguments_with_report(missing, FEATURES_EXAMPLE, report_path));
        CHECK(has_error_category(missing_config, "input-unreadable"));
        CHECK_NE(missing_config.stderr_text.find("config"), std::string::npos);
        CHECK_EQ(read_text_file(report_path), sentinel);

        const CliResult missing_features = run_cli(arguments_with_report(CONFIG_EXAMPLE, missing, report_path));
        CHECK(has_error_category(missing_features, "input-unreadable"));
        CHECK_NE(missing_features.stderr_text.find("features"), std::string::npos);
        CHECK_EQ(read_text_file(report_path), sentinel);
    }

    TEST_CASE("malformed TOML fails with toml-syntax and writes no report") {
        TempDirectory temp;
        const auto report_path = temp.path() / L"report.toml";
        const auto bad_config = temp.path() / L"bad-config.toml";
        write_text_file(bad_config, "format_version = [1\n");

        const CliResult config_result = run_cli(arguments_with_report(bad_config, FEATURES_EXAMPLE, report_path));
        CHECK(has_error_category(config_result, "toml-syntax"));
        CHECK_NE(config_result.stderr_text.find("config"), std::string::npos);
        CHECK_FALSE(std::filesystem::exists(report_path));

        const auto bad_features = temp.path() / L"bad-features.toml";
        write_text_file(bad_features, "format_version = 1\n[chinese\n");
        const CliResult features_result = run_cli(arguments_with_report(CONFIG_EXAMPLE, bad_features, report_path));
        CHECK(has_error_category(features_result, "toml-syntax"));
        CHECK_NE(features_result.stderr_text.find("features"), std::string::npos);
        CHECK_FALSE(std::filesystem::exists(report_path));
    }

    TEST_CASE("missing, extra, mistyped and wrongly sized fields fail with field-shape") {
        TempDirectory temp;
        const std::string valid_config = read_text_file(CONFIG_EXAMPLE);
        const std::string valid_features = read_text_file(FEATURES_EXAMPLE);
        const auto config_path = temp.path() / L"config.toml";
        const auto features_path = temp.path() / L"features.toml";
        const auto report_path = temp.path() / L"report.toml";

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
            const CliResult result = run_cli(arguments_with_report(config_path, features_path, report_path));
            CHECK(has_error_category(result, "field-shape"));
            CHECK_NE(result.stderr_text.find(test_case.expected_fragment), std::string::npos);
            CHECK_FALSE(std::filesystem::exists(report_path));
        }
    }

    TEST_CASE("invalid search option values fail with invalid-search-params") {
        TempDirectory temp;
        const auto report_path = temp.path() / L"report.toml";
        const std::vector<std::vector<std::wstring>> cases{
            {L"--budget", L"0"},
            {L"--budget=abc"},
            {L"--top-k", L"0"},
            {L"--flaw-penalty", L"-0.01"},
            {L"--flaw-penalty=nan"},
            {L"--time-limit-ms", L"0"},
            {L"--seed", L"-1"},
            {L"--seed", L"18446744073709551616"},
        };
        for (const auto& extra : cases) {
            const CliResult result = run_cli(append_options(
                arguments_with_report(CONFIG_EXAMPLE, FEATURES_EXAMPLE, report_path),
                extra
            ));
            CHECK(has_error_category(result, "invalid-search-params"));
            CHECK_FALSE(std::filesystem::exists(report_path));
        }
    }

    TEST_CASE("invalid feature semantics fail with invalid-features") {
        TempDirectory temp;
        const std::string valid_config = read_text_file(CONFIG_EXAMPLE);
        const std::string valid_features = read_text_file(FEATURES_EXAMPLE);
        const auto config_path = temp.path() / L"config.toml";
        const auto features_path = temp.path() / L"features.toml";
        const auto report_path = temp.path() / L"report.toml";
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
            const CliResult result = run_cli(arguments_with_report(config_path, features_path, report_path));
            CHECK(has_error_category(result, "invalid-features"));
            CHECK_NE(result.stderr_text.find(expected_code), std::string::npos);
            CHECK_FALSE(std::filesystem::exists(report_path));
        }
    }

    TEST_CASE("invalid configuration semantics fail with invalid-config") {
        TempDirectory temp;
        const std::string valid_config = read_text_file(CONFIG_EXAMPLE);
        const auto config_path = temp.path() / L"config.toml";
        const auto report_path = temp.path() / L"report.toml";

        write_text_file(
            config_path,
            replace_once(
                valid_config,
                "pain_costs = [0.0, 1.0, 2.0, 4.0, 8.0]",
                "pain_costs = [-1.0, 1.0, 2.0, 4.0, 8.0]"
            )
        );
        const CliResult result = run_cli(arguments_with_report(config_path, FEATURES_EXAMPLE, report_path));
        CHECK(has_error_category(result, "invalid-config"));
        CHECK_NE(result.stderr_text.find("metric.pain_costs[0]"), std::string::npos);
        CHECK_NE(result.stderr_text.find("out_of_range"), std::string::npos);
        CHECK_FALSE(std::filesystem::exists(report_path));
    }

    TEST_CASE("a valid layout plan that rejects qwerty fails with invalid-baseline") {
        TempDirectory temp;
        std::string text = read_text_file(CONFIG_EXAMPLE);
        text = replace_once(text, "{ pos = 19, val = \";\" }", "{ pos = 19, val = \",\" }");
        text = replace_once(text, "{ pos = 27, val = \",\" }", "{ pos = 27, val = \";\" }");
        const auto config_path = temp.path() / L"config.toml";
        const auto report_path = temp.path() / L"report.toml";
        write_text_file(config_path, text);

        const CliResult result = run_cli(arguments_with_report(config_path, FEATURES_EXAMPLE, report_path));
        CHECK(has_error_category(result, "invalid-baseline"));
        CHECK_NE(result.stderr_text.find("baseline_rejected"), std::string::npos);
        CHECK_FALSE(std::filesystem::exists(report_path));
    }

    TEST_CASE("a missing report parent or directory destination is report-unwritable and leaves no temp") {
        TempDirectory temp;
        const auto config_path = write_two_layout_fixture(temp.path());

        const auto missing_parent_report = temp.path() / L"missing" / L"report.toml";
        const CliResult missing_parent = run_cli(
            arguments_with_report(config_path, FEATURES_EXAMPLE, missing_parent_report)
        );
        CHECK(has_error_category(missing_parent, "report-unwritable"));
        CHECK_FALSE(std::filesystem::exists(missing_parent_report));
        CHECK_EQ(directory_names(temp.path()), std::vector<std::string>{"enumerable-config.toml"});

        const auto directory_report = temp.path() / L"report-directory";
        std::filesystem::create_directory(directory_report);
        const CliResult directory = run_cli(
            arguments_with_report(config_path, FEATURES_EXAMPLE, directory_report)
        );
        CHECK(has_error_category(directory, "report-unwritable"));
        CHECK(std::filesystem::is_directory(directory_report));
        CHECK(directory_names(directory_report).empty());
        CHECK_EQ(
            directory_names(temp.path()),
            (std::vector<std::string>{"enumerable-config.toml", "report-directory"}));
    }

    TEST_CASE("an atomic replace failure preserves the previous report and removes its temp file") {
        TempDirectory temp;
        const auto config_path = write_two_layout_fixture(temp.path());
        const auto report_path = temp.path() / L"report.toml";
        const auto arguments = arguments_with_report(config_path, FEATURES_EXAMPLE, report_path);

        const CliResult first = run_cli(arguments);
        REQUIRE_EQ(first.exit_code, 0);
        REQUIRE_EQ(first.stderr_text, "");
        const std::string previous = read_text_file(report_path);

        const HANDLE lock = CreateFileW(
            report_path.c_str(),
            GENERIC_READ,
            0,
            nullptr,
            OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL,
            nullptr
        );
        REQUIRE_NE(lock, INVALID_HANDLE_VALUE);

        const CliResult second = run_cli(append_options(arguments, {L"--seed", L"1"}));
        const bool unlocked = CloseHandle(lock) != 0;
        CHECK(unlocked);

        CHECK(has_error_category(second, "report-unwritable"));
        CHECK_EQ(read_text_file(report_path), previous);
        CHECK_EQ(
            directory_names(temp.path()),
            (std::vector<std::string>{"enumerable-config.toml", "report.toml"}));
    }

}
