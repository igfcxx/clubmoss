#include <doctest.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cli/args/args.hpp"
#include "cli/io/decoders.hpp"
#include "core/digest.hpp"
#include "core/run.hpp"

#include "_test_cli_helpers.hpp"
#include "_test_report_helpers.hpp"

namespace {

using namespace clubmoss::testing;
using namespace clubmoss;

constexpr auto CONFIG_EXAMPLE = L"examples/minimal/config.toml";
constexpr auto FEATURES_EXAMPLE = L"examples/minimal/features.toml";
constexpr std::string_view CONFIG_SHA256 = "ea24ed7261c0b01c8eea90836bcd054d87d059cbac10ab6d9bf8e03e6f6c4abe";
constexpr std::string_view FEATURES_SHA256 = "d729119409fc7d4a8c4122b3553d930265345b7bef88d85ac731006a0f941a8a";
constexpr auto REAL_CONFIG_EXAMPLE = L"examples/real-bilingual/config.toml";
constexpr auto REAL_FEATURES_EXAMPLE = L"examples/real-bilingual/features.toml";
constexpr std::string_view REAL_CONFIG_SHA256 = "b08cc640e71fc59912d30533c10651661a7246c6e52f0f019c30e1953775bb5f";
constexpr std::string_view REAL_FEATURES_SHA256 = "a7be8e942c08410ac6457ffdac4236793fcc26b1d7bf090c07b33c284b2ebd41";
constexpr std::int64_t CALIBRATION_SEED_VALUE = 4849344642024428371;

struct ReportOutput {
    std::string text;
    TomlTable root;
};

auto arguments(
    const std::filesystem::path& config_path,
    const std::filesystem::path& features_path,
    const std::filesystem::path& report_path,
    const std::vector<std::wstring>& extra = {}
) -> std::vector<std::wstring> {
    std::vector<std::wstring> result{
        L"--config",
        config_path.wstring(),
        L"--features",
        features_path.wstring(),
        L"--report",
        report_path.wstring(),
    };
    result.insert(result.end(), extra.begin(), extra.end());
    return result;
}

auto run_success(const std::vector<std::wstring>& cli_arguments, const std::filesystem::path& report_path)
    -> ReportOutput {
    const CliResult result = run_cli(cli_arguments);
    REQUIRE_EQ(result.exit_code, 0);
    REQUIRE_EQ(result.stderr_text, "");
    CHECK_EQ(result.stdout_text, "");
    ReportOutput output;
    output.text = read_text_file(report_path);
    output.root = parse_report(output.text);
    return output;
}

auto scalar_keys(
    const std::string& text,
    std::string_view header,
    std::string_view next_header
) -> std::vector<std::string> {
    const std::string marker = "\n" + std::string{header} + "\n";
    const std::size_t header_position = text.find(marker);
    if (header_position == std::string::npos) {
        throw std::runtime_error("missing section " + std::string{header});
    }
    const std::size_t body_start = header_position + marker.size();
    const std::size_t body_end = text.find("\n" + std::string{next_header} + "\n", body_start);
    if (body_end == std::string::npos) {
        throw std::runtime_error("missing section " + std::string{next_header});
    }
    std::vector<std::string> keys;
    std::size_t line_start = body_start;
    while (line_start < body_end) {
        const std::size_t line_end = text.find('\n', line_start);
        const std::string line = text.substr(line_start, line_end - line_start);
        const std::size_t equals = line.find(" = ");
        if (equals != std::string::npos) {
            keys.push_back(line.substr(0, equals));
        }
        line_start = line_end + 1;
    }
    return keys;
}

auto check_stable_section_order(const std::string& text, std::size_t candidate_count) -> void {
    std::size_t cursor = 0;
    expect_in_order(text, cursor, "format_version = 1\n");
    expect_in_order(text, cursor, "\n[inputs]\n");
    expect_in_order(text, cursor, "\n[search]\n");
    expect_in_order(text, cursor, "\n[summary]\n");
    expect_in_order(text, cursor, "\n[evaluations]\n");
    expect_in_order(text, cursor, "\n[timings]\n");
    expect_in_order(text, cursor, "\n[config.layout]\n");
    expect_in_order(text, cursor, "\n[config.metric]\n");
    expect_in_order(text, cursor, "\n[config.limits]\n");
    expect_in_order(text, cursor, "\n[config.weights.chinese]\n");
    expect_in_order(text, cursor, "\n[config.weights.english]\n");
    expect_in_order(text, cursor, "\n[config.engine]\n");
    expect_in_order(text, cursor, "\n[calibration]\n");
    for (int slot = 0; slot < 6; ++slot) {
        expect_in_order(text, cursor, "\n[[calibration.slots]]\n");
    }
    expect_in_order(text, cursor, "\n[baseline]\n");
    expect_in_order(text, cursor, "\n[baseline.chinese]\n");
    expect_in_order(text, cursor, "\n[baseline.english]\n");
    for (std::size_t index = 0; index < candidate_count; ++index) {
        expect_in_order(text, cursor, "\n[[candidates]]\n");
        expect_in_order(text, cursor, "\n[candidates.chinese]\n");
        expect_in_order(text, cursor, "\n[candidates.english]\n");
    }
}

auto is_hex_digest(std::string_view text) -> bool {
    if (text.size() != 64) {
        return false;
    }
    for (const char character : text) {
        const bool digit = character >= '0' and character <= '9';
        const bool lower = character >= 'a' and character <= 'f';
        if (not digit and not lower) {
            return false;
        }
    }
    return true;
}

auto is_stop_reason(std::string_view token) -> bool {
    return token == "budget_exhausted" or token == "epoch_stagnation" or token == "restart_stagnation"
           or token == "search_space_exhausted" or token == "time_limit_exceeded" or token == "cancelled";
}

auto is_finger(std::string_view token) -> bool {
    return token == "left_pinky" or token == "left_ring" or token == "left_middle" or token == "left_index"
           or token == "left_thumb" or token == "right_thumb" or token == "right_index" or token == "right_middle"
           or token == "right_ring" or token == "right_pinky";
}

auto check_language_evaluation(
    const TomlTable& block,
    std::string_view language,
    const std::array<double, 3>& weights
) -> double {
    const TomlTable& table = sub_table(block, language);
    const std::vector<double> raw = get_reals(table, "raw_costs");
    const std::vector<double> normalized = get_reals(table, "normalized");
    const std::vector<double> unclamped = get_reals(table, "unclamped");
    const std::vector<std::int64_t> clamp_counts = get_ints(table, "clamp_counts");
    const std::vector<double> contributions = get_reals(table, "contributions");
    REQUIRE_EQ(raw.size(), 3U);
    REQUIRE_EQ(normalized.size(), 3U);
    REQUIRE_EQ(unclamped.size(), 3U);
    REQUIRE_EQ(clamp_counts.size(), 3U);
    REQUIRE_EQ(contributions.size(), 3U);

    double contribution_sum = 0.0;
    for (std::size_t metric = 0; metric < 3; ++metric) {
        CHECK(std::isfinite(raw[metric]));
        CHECK(std::isfinite(unclamped[metric]));
        CHECK_GE(unclamped[metric], -1e-12);
        CHECK_LE(unclamped[metric], 1.0 + 1e-12);
        CHECK_GE(normalized[metric], 0.0);
        CHECK_LE(normalized[metric], 1.0);
        const bool valid_clamp_count = clamp_counts[metric] == 0 or clamp_counts[metric] == 1;
        CHECK(valid_clamp_count);
        const double expected_normalized =
            clamp_counts[metric] == 0 ? unclamped[metric]
                                      : (unclamped[metric] < 0.0 ? 0.0 : 1.0);
        CHECK_EQ(normalized[metric], doctest::Approx(expected_normalized).epsilon(1e-12));
        CHECK_EQ(
            contributions[metric],
            doctest::Approx(weights[metric] * normalized[metric]).epsilon(1e-12));
        contribution_sum += contributions[metric];
    }

    const auto& vetoes = get_array(table, "vetoes");
    const std::int64_t violation_count = get_int(table, "violation_count");
    CHECK_EQ(static_cast<std::size_t>(violation_count), vetoes.size());
    for (const TomlValue& veto_value : vetoes) {
        const TomlTable& veto = as_table(veto_value, "veto");
        const std::string rule = get_string(veto, "rule");
        const bool known_rule =
            rule == "finger_usage" or rule == "hand_usage_imbalance" or rule == "finger_movement_share"
            or rule == "hand_movement_imbalance" or rule == "ngram_pain";
        CHECK(known_rule);
        const double actual = get_real(veto, "actual");
        const double threshold = get_real(veto, "threshold");
        CHECK(std::isfinite(actual));
        CHECK(std::isfinite(threshold));
        CHECK_GT(actual, threshold);
        if (rule == "finger_usage" or rule == "finger_movement_share") {
            CHECK(has_member(veto, "finger"));
            CHECK(is_finger(get_string(veto, "finger")));
            CHECK_FALSE(has_member(veto, "keys"));
        } else if (rule == "ngram_pain") {
            CHECK_FALSE(has_member(veto, "finger"));
            CHECK(has_member(veto, "keys"));
            const auto& keys = get_array(veto, "keys");
            const bool valid_ngram_length = keys.size() == 2 or keys.size() == 3;
            CHECK(valid_ngram_length);
            for (const TomlValue& key : keys) {
                const std::string symbol = as_string(key, "keys");
                CHECK_EQ(symbol.size(), 1U);
                CHECK_NE(std::string{"ABCDEFGHIJKLMNOPQRSTUVWXYZ,./;"}.find(symbol), std::string::npos);
            }
        } else {
            CHECK_FALSE(has_member(veto, "finger"));
            CHECK_FALSE(has_member(veto, "keys"));
        }
    }
    return contribution_sum;
}

auto language_weights(const TomlTable& root, std::string_view language) -> std::array<double, 3> {
    const TomlTable& weights = sub_table(sub_table(root, "config"), "weights");
    const TomlTable& table = sub_table(weights, language);
    return {
        get_real(table, "key_cost"),
        get_real(table, "dis_cost"),
        get_real(table, "seq_cost"),
    };
}

auto check_evaluation_block(const TomlTable& block, const TomlTable& root) -> void {
    const std::string layout = layout_string(block);
    REQUIRE_EQ(layout.size(), 30U);
    for (std::size_t index = 0; index < layout.size(); ++index) {
        CHECK_NE(std::string{"ABCDEFGHIJKLMNOPQRSTUVWXYZ,./;"}.find(layout[index]), std::string::npos);
    }
    const double chinese_sum = check_language_evaluation(block, "chinese", language_weights(root, "chinese"));
    const double english_sum = check_language_evaluation(block, "english", language_weights(root, "english"));
    CHECK_EQ(
        get_real(block, "total_score"),
        doctest::Approx(chinese_sum + english_sum).epsilon(1e-12));
    const std::int64_t chinese_violations = get_int(sub_table(block, "chinese"), "violation_count");
    const std::int64_t english_violations = get_int(sub_table(block, "english"), "violation_count");
    CHECK_EQ(get_int(block, "violation_count"), chinese_violations + english_violations);
    CHECK_EQ(get_bool(block, "feasible"), get_int(block, "violation_count") == 0);
}

auto check_layout_is_qwerty(const TomlTable& block) -> void {
    CHECK_EQ(layout_string(block), qwerty_layout_string());
}

auto check_calibration_section(const TomlTable& root) -> void {
    const TomlTable& calibration = sub_table(root, "calibration");
    const std::int64_t calibration_evaluations = get_int(sub_table(root, "evaluations"), "calibration");
    CHECK_EQ(get_int(calibration, "algorithm_version"), 1);
    CHECK_EQ(get_int(calibration, "numeric_policy_version"), 1);
    CHECK_EQ(get_int(calibration, "seed"), CALIBRATION_SEED_VALUE);
    CHECK_EQ(get_int(calibration, "evaluation_budget"), 1024);
    CHECK_EQ(get_int(calibration, "evaluations_used"), calibration_evaluations);
    CHECK_GT(calibration_evaluations, 0);
    CHECK(is_hex_digest(get_string(calibration, "domain_id")));

    const auto& slots = as_array(member(calibration, "slots"), "calibration.slots");
    REQUIRE_EQ(slots.size(), 6U);
    constexpr std::array<std::string_view, 6> languages{
        "chinese", "chinese", "chinese", "english", "english", "english",
    };
    constexpr std::array<std::string_view, 6> metrics{
        "key_cost", "dis_cost", "seq_cost", "key_cost", "dis_cost", "seq_cost",
    };
    std::int64_t summed_evaluations = 0;
    for (std::size_t index = 0; index < slots.size(); ++index) {
        const TomlTable& slot = as_table(slots[index], "calibration slot");
        CHECK_EQ(get_int(slot, "index"), static_cast<std::int64_t>(index));
        CHECK_EQ(get_string(slot, "language"), std::string{languages[index]});
        CHECK_EQ(get_string(slot, "metric"), std::string{metrics[index]});
        const std::string basis = get_string(slot, "basis");
        const bool known_basis = basis == "analytic" or basis == "searched" or basis == "constant";
        CHECK(known_basis);
        if (index % 3 == 0) {
            const bool analytic_or_constant = basis == "analytic" or basis == "constant";
            CHECK(analytic_or_constant);
            CHECK_EQ(get_int(slot, "evaluations_used"), 0);
        } else {
            const bool searched_or_constant = basis == "searched" or basis == "constant";
            CHECK(searched_or_constant);
        }
        const double minimum = get_real(slot, "min");
        const double maximum = get_real(slot, "max");
        CHECK(std::isfinite(minimum));
        CHECK(std::isfinite(maximum));
        CHECK_LE(minimum, maximum);
        const std::int64_t used = get_int(slot, "evaluations_used");
        CHECK_GE(used, 0);
        summed_evaluations += used;
    }
    CHECK_EQ(summed_evaluations, calibration_evaluations);
}

auto check_summary_and_counts(
    const ReportOutput& report,
    std::int64_t budget,
    std::int64_t requested_k,
    std::size_t candidate_count
) -> void {
    const TomlTable& summary = sub_table(report.root, "summary");
    CHECK(is_stop_reason(get_string(summary, "stop_reason")));
    CHECK_EQ(get_int(summary, "requested_k"), requested_k);
    CHECK_EQ(get_int(summary, "feasible_count"), static_cast<std::int64_t>(candidate_count));
    CHECK_GE(get_int(summary, "epochs"), 0);
    CHECK_GE(get_int(summary, "restarts"), 0);
    const std::int64_t inserted = get_int(summary, "archive_inserted_count");
    const std::int64_t duplicates = get_int(summary, "archive_duplicate_count");
    CHECK_GE(inserted, 0);
    CHECK_GE(duplicates, 0);
    CHECK_EQ(get_int(summary, "archive_evicted_count"), 0);
    CHECK_FALSE(get_bool(summary, "archive_truncated"));

    const TomlTable& evaluations = sub_table(report.root, "evaluations");
    const std::int64_t calibration = get_int(evaluations, "calibration");
    const std::int64_t search = get_int(evaluations, "search");
    CHECK_EQ(calibration, get_int(sub_table(report.root, "calibration"), "evaluations_used"));
    CHECK_GT(calibration, 0);
    CHECK_GT(search, 0);
    CHECK_LE(search, budget);
    CHECK_EQ(inserted + duplicates, search);

    const TomlTable& timings = sub_table(report.root, "timings");
    for (const char* key : {
             "validation_problem_ms",
             "calibration_ms",
             "baseline_ms",
             "search_ms",
             "ranking_finalization_ms",
             "total_ms",
             "cli_elapsed_ms",
         }) {
        const double value = get_real(timings, key);
        CHECK(std::isfinite(value));
        CHECK_GE(value, 0.0);
    }
    CHECK_GE(get_real(timings, "total_ms"), get_real(timings, "search_ms"));
}

auto check_full_config(const TomlTable& root) -> void {
    const TomlTable& config = sub_table(root, "config");

    const TomlTable& layout = sub_table(config, "layout");
    const auto& fixed_keys = get_array(layout, "fixed_keys");
    REQUIRE_EQ(fixed_keys.size(), 4U);
    const std::vector<std::pair<std::int64_t, std::string>> expected_fixed{
        {19, ";"}, {27, ","}, {28, "."}, {29, "/"},
    };
    for (std::size_t index = 0; index < expected_fixed.size(); ++index) {
        const TomlTable& key = as_table(fixed_keys[index], "fixed_keys");
        CHECK_EQ(get_int(key, "pos"), expected_fixed[index].first);
        CHECK_EQ(get_string(key, "val"), expected_fixed[index].second);
    }
    const auto& zones = get_array(layout, "mutable_zones");
    REQUIRE_EQ(zones.size(), 2U);
    const TomlTable& big_zone = as_table(zones[0], "mutable_zones");
    const TomlTable& small_zone = as_table(zones[1], "mutable_zones");
    CHECK_EQ(
        get_ints(big_zone, "positions"),
        (std::vector<std::int64_t>{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 24, 25, 26}));
    CHECK_EQ(
        get_array(big_zone, "values").size(),
        22U);
    std::vector<std::string> big_values;
    for (const TomlValue& value : get_array(big_zone, "values")) {
        big_values.push_back(as_string(value, "values"));
    }
    CHECK_EQ(
        big_values,
        (std::vector<std::string>{
            "A", "B", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M",
            "N", "O", "P", "Q", "R", "S", "T", "U", "W", "Y",
        }));
    CHECK_EQ(get_ints(small_zone, "positions"), (std::vector<std::int64_t>{20, 21, 22, 23}));
    std::vector<std::string> small_values;
    for (const TomlValue& value : get_array(small_zone, "values")) {
        small_values.push_back(as_string(value, "values"));
    }
    CHECK_EQ(small_values, (std::vector<std::string>{"C", "V", "X", "Z"}));

    const TomlTable& metric = sub_table(config, "metric");
    CHECK_EQ(
        get_reals(metric, "key_costs"),
        (std::vector<double>{
            9, 5, 3, 6, 7, 9, 6, 3, 5, 9,
            1, 0, 0, 0, 5, 5, 0, 0, 0, 1,
            8, 8, 6, 4, 9, 6, 4, 6, 8, 8,
        }));
    const auto& coordinates = get_array(metric, "coordinates");
    REQUIRE_EQ(coordinates.size(), 30U);
    CHECK_EQ(as_real(as_array(coordinates[0], "coordinates")[0]), 0.0);
    CHECK_EQ(as_real(as_array(coordinates[0], "coordinates")[1]), 0.0);
    CHECK_EQ(as_real(as_array(coordinates[29], "coordinates")[0]), doctest::Approx(9.75));
    CHECK_EQ(as_real(as_array(coordinates[29], "coordinates")[1]), doctest::Approx(2.0));
    const std::vector<std::int64_t> fingers = get_ints(metric, "fingers");
    REQUIRE_EQ(fingers.size(), 30U);
    CHECK_EQ(
        std::vector<std::int64_t>(fingers.begin(), fingers.begin() + 10),
        (std::vector<std::int64_t>{0, 1, 2, 3, 3, 6, 7, 8, 9, 9}));
    CHECK_EQ(
        std::vector<std::int64_t>(fingers.begin() + 10, fingers.begin() + 20),
        (std::vector<std::int64_t>{0, 1, 2, 3, 3, 6, 7, 8, 9, 9}));
    CHECK_EQ(
        std::vector<std::int64_t>(fingers.begin() + 20, fingers.end()),
        (std::vector<std::int64_t>{0, 1, 2, 3, 3, 6, 7, 8, 9, 9}));
    CHECK_EQ(get_array(metric, "finger_bases").size(), 10U);
    const auto& pain_levels = get_array(metric, "pain_levels");
    REQUIRE_EQ(pain_levels.size(), 30U);
    for (const TomlValue& row : pain_levels) {
        const auto& values = as_array(row, "pain_levels");
        REQUIRE_EQ(values.size(), 30U);
        for (const TomlValue& value : values) {
            CHECK_EQ(as_int(value, "pain_levels"), 0);
        }
    }
    CHECK_EQ(get_reals(metric, "pain_costs"), (std::vector<double>{0, 1, 2, 4, 8}));

    const TomlTable& limits = sub_table(config, "limits");
    CHECK_EQ(
        get_reals(limits, "finger_use_limits"),
        (std::vector<double>{0.12, 0.16, 0.25, 0.25, 100.0, 100.0, 0.25, 0.25, 0.16, 0.12}));
    CHECK_EQ(
        get_reals(limits, "finger_mov_limits"),
        (std::vector<double>{0.12, 0.16, 0.25, 0.25, 100.0, 100.0, 0.25, 0.25, 0.16, 0.12}));
    CHECK_EQ(get_real(limits, "hand_use_imbalance_limit"), 0.025);
    CHECK_EQ(get_real(limits, "hand_mov_imbalance_limit"), 0.05);
    CHECK_EQ(get_int(limits, "allowed_pain_level"), 3);
    CHECK_EQ(get_int(limits, "top_k_ngrams"), 10);

    const TomlTable& weights = sub_table(config, "weights");
    for (const char* language : {"chinese", "english"}) {
        const TomlTable& entry = sub_table(weights, language);
        CHECK_EQ(get_real(entry, "key_cost"), 1.0);
        CHECK_EQ(get_real(entry, "dis_cost"), 1.0);
        CHECK_EQ(get_real(entry, "seq_cost"), 1.0);
    }

    const TomlTable& engine = sub_table(config, "engine");
    CHECK_EQ(get_int(engine, "population_size"), 16);
    CHECK_EQ(get_int(engine, "max_epochs"), 5);
    CHECK_EQ(get_int(engine, "epoch_stagnation_limit"), 2);
    CHECK_EQ(get_int(engine, "max_restarts"), 0);
}

auto make_config_variant(
    const std::filesystem::path& directory,
    std::string_view name,
    const std::string& text
) -> std::filesystem::path {
    const std::filesystem::path path = directory / (std::string{name} + ".toml");
    write_text_file(path, text);
    return path;
}

auto make_two_layout_config(const std::filesystem::path& directory) -> std::filesystem::path {
    return make_config_variant(
        directory,
        "enumerable",
        relaxed_limits_config(single_zone_config(read_text_file(CONFIG_EXAMPLE), {20, 21}, {"Z", "X"}))
    );
}

// ---------------------------------------------------------------------------
// Independent token vocabulary used to compare the report against core values.
// ---------------------------------------------------------------------------

auto stop_reason_token(StopReason reason) -> std::string_view {
    switch (reason) {
        case StopReason::BudgetExhausted:
            return "budget_exhausted";
        case StopReason::EpochStagnation:
            return "epoch_stagnation";
        case StopReason::RestartStagnation:
            return "restart_stagnation";
        case StopReason::SearchSpaceExhausted:
            return "search_space_exhausted";
        case StopReason::TimeLimitExceeded:
            return "time_limit_exceeded";
        case StopReason::Cancelled:
            return "cancelled";
    }
    return {};
}

auto basis_token(RangeBasis basis) -> std::string_view {
    switch (basis) {
        case RangeBasis::Analytic:
            return "analytic";
        case RangeBasis::Searched:
            return "searched";
        case RangeBasis::Constant:
            return "constant";
    }
    return {};
}

auto option_source_token(cli::OptionSource source) -> std::string_view {
    return source == cli::OptionSource::Default ? "default" : "command-line";
}

auto language_token(Language language) -> std::string_view {
    return language == Language::Chinese ? "chinese" : "english";
}

auto metric_token(MetricId metric) -> std::string_view {
    switch (metric) {
        case MetricId::KeyCost:
            return "key_cost";
        case MetricId::DisCost:
            return "dis_cost";
        case MetricId::SeqCost:
            return "seq_cost";
    }
    return {};
}

auto rule_token(VetoRule rule) -> std::string_view {
    switch (rule) {
        case VetoRule::FingerUsage:
            return "finger_usage";
        case VetoRule::HandUsageImbalance:
            return "hand_usage_imbalance";
        case VetoRule::FingerMovementShare:
            return "finger_movement_share";
        case VetoRule::HandMovementImbalance:
            return "hand_movement_imbalance";
        case VetoRule::NgramPain:
            return "ngram_pain";
    }
    return {};
}

auto finger_token(Finger finger) -> std::string_view {
    switch (finger) {
        case Finger::LeftPinky:
            return "left_pinky";
        case Finger::LeftRing:
            return "left_ring";
        case Finger::LeftMiddle:
            return "left_middle";
        case Finger::LeftIndex:
            return "left_index";
        case Finger::LeftThumb:
            return "left_thumb";
        case Finger::RightThumb:
            return "right_thumb";
        case Finger::RightIndex:
            return "right_index";
        case Finger::RightMiddle:
            return "right_middle";
        case Finger::RightRing:
            return "right_ring";
        case Finger::RightPinky:
            return "right_pinky";
    }
    return {};
}

auto request_for(const std::filesystem::path& config_path, const std::filesystem::path& features_path)
    -> RunRequest {
    const std::string config_text = read_text_file(config_path);
    const std::string features_text = read_text_file(features_path);
    auto config_document = cli::parse_toml(config_text);
    if (not config_document.has_value()) {
        throw std::runtime_error("test config is not valid TOML");
    }
    auto features_document = cli::parse_toml(features_text);
    if (not features_document.has_value()) {
        throw std::runtime_error("test features are not valid TOML");
    }
    auto config = cli::decode_config(*config_document);
    if (not config.has_value()) {
        throw std::runtime_error("test config does not decode: " + config.error().detail);
    }
    auto features = cli::decode_features(*features_document);
    if (not features.has_value()) {
        throw std::runtime_error("test features do not decode: " + features.error().detail);
    }
    return RunRequest{.features = std::move(*features), .config = std::move(*config), .params = SearchParams{}};
}

auto expect_evaluation_matches(
    const TomlTable& block,
    const clubmoss::Evaluation& evaluation
) -> void {
    CHECK_EQ(layout_string(block).size(), 30U);
    CHECK_EQ(get_bool(block, "feasible"), evaluation.feasible);
    CHECK_EQ(get_int(block, "violation_count"), static_cast<std::int64_t>(evaluation.violation_count));
    CHECK_EQ(get_real(block, "total_score"), evaluation.total_score);
    for (const Language language : {Language::Chinese, Language::English}) {
        const std::size_t language_index = std::to_underlying(language);
        const TomlTable& table = sub_table(block, language_token(language));
        const std::vector<double> raw = get_reals(table, "raw_costs");
        const std::vector<double> normalized = get_reals(table, "normalized");
        const std::vector<double> unclamped = get_reals(table, "unclamped");
        const std::vector<std::int64_t> clamp_counts = get_ints(table, "clamp_counts");
        const std::vector<double> contributions = get_reals(table, "contributions");
        REQUIRE_EQ(raw.size(), 3U);
        REQUIRE_EQ(normalized.size(), 3U);
        REQUIRE_EQ(unclamped.size(), 3U);
        REQUIRE_EQ(clamp_counts.size(), 3U);
        REQUIRE_EQ(contributions.size(), 3U);
        for (std::size_t metric_index = 0; metric_index < 3; ++metric_index) {
            const MetricSlot slot{
                .language = language,
                .metric = static_cast<MetricId>(metric_index),
            };
            CHECK_EQ(raw[metric_index], evaluation.raw_costs[language_index].at(slot.metric));
            CHECK_EQ(unclamped[metric_index], evaluation.normalized[slot.index()].unclamped);
            CHECK_EQ(normalized[metric_index], evaluation.normalized[slot.index()].normalized);
            CHECK_EQ(
                clamp_counts[metric_index],
                static_cast<std::int64_t>(evaluation.normalized[slot.index()].clamp_count));
            CHECK_EQ(contributions[metric_index], evaluation.contributions[slot.index()]);
        }
        const auto& vetoes = get_array(table, "vetoes");
        const VetoReport& expected = evaluation.vetoes[language_index];
        CHECK_EQ(vetoes.size(), expected.violations.size());
        CHECK_EQ(get_int(table, "violation_count"), static_cast<std::int64_t>(expected.violation_count()));
        REQUIRE_EQ(vetoes.size(), expected.violations.size());
        for (std::size_t index = 0; index < vetoes.size(); ++index) {
            const TomlTable& veto = as_table(vetoes[index], "veto");
            const VetoViolation& violation = expected.violations[index];
            CHECK_EQ(get_string(veto, "rule"), std::string{rule_token(violation.rule)});
            CHECK_EQ(get_real(veto, "actual"), violation.actual);
            CHECK_EQ(get_real(veto, "threshold"), violation.threshold);
            CHECK_EQ(has_member(veto, "finger"), violation.finger.has_value());
            if (violation.finger.has_value()) {
                CHECK_EQ(get_string(veto, "finger"), std::string{finger_token(*violation.finger)});
            }
            CHECK_EQ(has_member(veto, "keys"), not violation.keys.empty());
            if (not violation.keys.empty()) {
                const auto& keys = get_array(veto, "keys");
                REQUIRE_EQ(keys.size(), violation.keys.size());
                for (std::size_t key_index = 0; key_index < keys.size(); ++key_index) {
                    CHECK_EQ(as_string(keys[key_index]), std::string(1, violation.keys[key_index].raw()));
                }
            }
        }
    }
}

auto expect_report_matches_run_result(
    const TomlTable& root,
    const RunResult& expected,
    const std::filesystem::path& config_path,
    const std::filesystem::path& features_path,
    const cli::SearchOptionSources& sources = {}
) -> void {
    const TomlTable& inputs = sub_table(root, "inputs");
    CHECK_EQ(get_string(inputs, "config_path"), config_path.string());
    CHECK_EQ(get_string(inputs, "features_path"), features_path.string());
    CHECK_EQ(get_string(inputs, "config_sha256"), sha256(read_text_file(config_path)).to_hex());
    CHECK_EQ(get_string(inputs, "features_sha256"), sha256(read_text_file(features_path)).to_hex());

    const TomlTable& search = sub_table(root, "search");
    CHECK_EQ(get_string(search, "seed"), std::to_string(expected.params().seed));
    CHECK_EQ(get_string(search, "seed_source"), std::string{option_source_token(sources.seed)});
    CHECK_EQ(get_int(search, "evaluation_budget"), static_cast<std::int64_t>(expected.params().evaluation_budget));
    CHECK_EQ(
        get_string(search, "evaluation_budget_source"),
        std::string{option_source_token(sources.evaluation_budget)});
    CHECK_EQ(get_int(search, "top_k"), static_cast<std::int64_t>(expected.params().top_k));
    CHECK_EQ(get_string(search, "top_k_source"), std::string{option_source_token(sources.top_k)});
    CHECK_EQ(get_real(search, "flaw_penalty"), expected.params().flaw_penalty);
    CHECK_EQ(get_string(search, "flaw_penalty_source"), std::string{option_source_token(sources.flaw_penalty)});
    CHECK_FALSE(expected.params().time_limit_ms.has_value());
    CHECK_EQ(get_int(search, "time_limit_ms"), 0);
    CHECK_EQ(
        get_string(search, "time_limit_ms_source"),
        std::string{option_source_token(sources.time_limit_ms)});

    const SearchSummary& summary = expected.search();
    const TomlTable& summary_table = sub_table(root, "summary");
    CHECK_EQ(get_string(summary_table, "stop_reason"), std::string{stop_reason_token(summary.stop_reason)});
    CHECK_EQ(get_int(summary_table, "requested_k"), static_cast<std::int64_t>(expected.params().top_k));
    CHECK_EQ(
        get_int(summary_table, "feasible_count"),
        static_cast<std::int64_t>(expected.ranked_candidates().size()));
    CHECK_EQ(get_int(summary_table, "epochs"), static_cast<std::int64_t>(summary.epochs));
    CHECK_EQ(get_int(summary_table, "restarts"), static_cast<std::int64_t>(summary.restarts));
    CHECK_EQ(
        get_int(summary_table, "archive_inserted_count"),
        static_cast<std::int64_t>(summary.archive_stats.inserted_count));
    CHECK_EQ(
        get_int(summary_table, "archive_duplicate_count"),
        static_cast<std::int64_t>(summary.archive_stats.duplicate_count));
    CHECK_EQ(
        get_int(summary_table, "archive_evicted_count"),
        static_cast<std::int64_t>(summary.archive_stats.evicted_count));
    CHECK_EQ(get_bool(summary_table, "archive_truncated"), summary.archive_stats.truncated);
    CHECK_EQ(has_member(summary_table, "best_loss"), summary.best_loss.has_value());
    if (summary.best_loss.has_value()) {
        CHECK_EQ(get_real(summary_table, "best_loss"), *summary.best_loss);
    }

    const TomlTable& evaluations = sub_table(root, "evaluations");
    CHECK_EQ(
        get_int(evaluations, "calibration"),
        static_cast<std::int64_t>(expected.stats().calibration_evaluations));
    CHECK_EQ(get_int(evaluations, "search"), static_cast<std::int64_t>(expected.stats().search_evaluations));

    const TomlTable& timings = sub_table(root, "timings");
    // Stage durations are observations of the CLI's own run and cannot be compared to a
    // separately executed in-process run. Their keys and nonnegativity are checked elsewhere.
    for (const char* key : {
             "validation_problem_ms",
             "calibration_ms",
             "baseline_ms",
             "search_ms",
             "ranking_finalization_ms",
             "total_ms",
             "cli_elapsed_ms",
         }) {
        CHECK_GE(get_real(timings, key), 0.0);
    }

    const Calibration& calibration = expected.calibration();
    const TomlTable& calibration_table = sub_table(root, "calibration");
    CHECK_EQ(get_int(calibration_table, "algorithm_version"), CALIBRATION_ALGORITHM_VERSION);
    CHECK_EQ(get_int(calibration_table, "numeric_policy_version"), NUMERIC_POLICY_VERSION);
    CHECK_EQ(get_int(calibration_table, "seed"), static_cast<std::int64_t>(CALIBRATION_SEED));
    CHECK_EQ(get_int(calibration_table, "evaluation_budget"), static_cast<std::int64_t>(CALIBRATION_EVALUATION_BUDGET));
    CHECK_EQ(get_int(calibration_table, "evaluations_used"), static_cast<std::int64_t>(calibration.evaluations_used));
    CHECK_EQ(get_string(calibration_table, "domain_id"), calibration.domain_id.to_hex());
    const auto& slots = as_array(member(calibration_table, "slots"), "calibration.slots");
    REQUIRE_EQ(slots.size(), 6U);
    for (std::size_t index = 0; index < 6; ++index) {
        const TomlTable& slot = as_table(slots[index], "calibration slot");
        const CalibrationSlot& expected_slot = calibration.slots[index];
        CHECK_EQ(get_int(slot, "index"), static_cast<std::int64_t>(index));
        CHECK_EQ(get_string(slot, "language"), std::string{language_token(expected_slot.slot.language)});
        CHECK_EQ(get_string(slot, "metric"), std::string{metric_token(expected_slot.slot.metric)});
        CHECK_EQ(get_string(slot, "basis"), std::string{basis_token(expected_slot.range.basis)});
        CHECK_EQ(get_real(slot, "min"), expected_slot.range.min);
        CHECK_EQ(get_real(slot, "max"), expected_slot.range.max);
        CHECK_EQ(get_int(slot, "evaluations_used"), static_cast<std::int64_t>(expected_slot.evaluations_used));
    }

    const TomlTable& config = sub_table(root, "config");
    const Config& expected_config = expected.config();
    const TomlTable& layout = sub_table(config, "layout");
    const auto& fixed_keys = get_array(layout, "fixed_keys");
    REQUIRE_EQ(fixed_keys.size(), expected_config.layout().fixed_keys().size());
    for (std::size_t index = 0; index < fixed_keys.size(); ++index) {
        const TomlTable& key = as_table(fixed_keys[index], "fixed_keys");
        CHECK_EQ(
            get_int(key, "pos"),
            static_cast<std::int64_t>(expected_config.layout().fixed_keys()[index].pos.index()));
        CHECK_EQ(get_string(key, "val"), std::string(1, expected_config.layout().fixed_keys()[index].val.raw()));
    }
    const auto& zones = get_array(layout, "mutable_zones");
    REQUIRE_EQ(zones.size(), expected_config.layout().zones().size());
    for (std::size_t zone_index = 0; zone_index < zones.size(); ++zone_index) {
        const TomlTable& zone = as_table(zones[zone_index], "mutable_zones");
        const Zone& expected_zone = expected_config.layout().zones()[zone_index];
        const auto positions = get_ints(zone, "positions");
        const auto& values = get_array(zone, "values");
        REQUIRE_EQ(positions.size(), expected_zone.positions.size());
        REQUIRE_EQ(values.size(), expected_zone.values.size());
        for (std::size_t index = 0; index < positions.size(); ++index) {
            CHECK_EQ(positions[index], static_cast<std::int64_t>(expected_zone.positions[index].index()));
            CHECK_EQ(as_string(values[index]), std::string(1, expected_zone.values[index].raw()));
        }
    }
    const TomlTable& metric = sub_table(config, "metric");
    const MetricParameters& expected_metric = expected_config.metric();
    const std::vector<double> key_costs = get_reals(metric, "key_costs");
    const std::vector<std::int64_t> fingers = get_ints(metric, "fingers");
    const auto& coordinates = get_array(metric, "coordinates");
    REQUIRE_EQ(key_costs.size(), 30U);
    REQUIRE_EQ(fingers.size(), 30U);
    REQUIRE_EQ(coordinates.size(), 30U);
    for (std::size_t index = 0; index < 30; ++index) {
        CHECK_EQ(key_costs[index], expected_metric.key_costs()[index]);
        const auto& coordinate = as_array(coordinates[index], "coordinates");
        REQUIRE_EQ(coordinate.size(), 2U);
        CHECK_EQ(as_real(coordinate[0]), expected_metric.coordinates()[index].x);
        CHECK_EQ(as_real(coordinate[1]), expected_metric.coordinates()[index].y);
        CHECK_EQ(fingers[index], static_cast<std::int64_t>(std::to_underlying(expected_metric.fingers()[index])));
    }
    const auto& bases = get_array(metric, "finger_bases");
    REQUIRE_EQ(bases.size(), 10U);
    for (std::size_t index = 0; index < 10; ++index) {
        const auto& base = as_array(bases[index], "finger_bases");
        REQUIRE_EQ(base.size(), 2U);
        CHECK_EQ(as_real(base[0]), expected_metric.finger_bases()[index].x);
        CHECK_EQ(as_real(base[1]), expected_metric.finger_bases()[index].y);
    }
    for (std::size_t row = 0; row < 30; ++row) {
        const auto& level_row = as_array(get_array(metric, "pain_levels")[row], "pain_levels");
        for (std::size_t column = 0; column < 30; ++column) {
            CHECK_EQ(
                as_int(level_row[column]),
                static_cast<std::int64_t>(std::to_underlying(expected_metric.pain_levels()[row][column])));
        }
    }
    CHECK_EQ(get_reals(metric, "pain_costs"), std::vector<double>(
        expected_metric.pain_costs().begin(),
        expected_metric.pain_costs().end()
    ));
    const TomlTable& limits = sub_table(config, "limits");
    const VetoLimits& expected_limits = expected_config.limits();
    CHECK_EQ(get_reals(limits, "finger_use_limits"), std::vector<double>(
        expected_limits.finger_use_limits().begin(),
        expected_limits.finger_use_limits().end()
    ));
    CHECK_EQ(get_reals(limits, "finger_mov_limits"), std::vector<double>(
        expected_limits.finger_mov_limits().begin(),
        expected_limits.finger_mov_limits().end()
    ));
    CHECK_EQ(get_real(limits, "hand_use_imbalance_limit"), expected_limits.hand_use_imbalance_limit());
    CHECK_EQ(get_real(limits, "hand_mov_imbalance_limit"), expected_limits.hand_mov_imbalance_limit());
    CHECK_EQ(
        get_int(limits, "allowed_pain_level"),
        static_cast<std::int64_t>(std::to_underlying(expected_limits.allowed_pain_level())));
    CHECK_EQ(get_int(limits, "top_k_ngrams"), static_cast<std::int64_t>(expected_limits.top_k_ngrams()));
    for (const auto [language, name] :
         {std::pair{Language::Chinese, "chinese"}, std::pair{Language::English, "english"}}) {
        const TomlTable& weights = sub_table(sub_table(config, "weights"), name);
        CHECK_EQ(get_real(weights, "key_cost"), expected_config.weights().at(language, MetricId::KeyCost));
        CHECK_EQ(get_real(weights, "dis_cost"), expected_config.weights().at(language, MetricId::DisCost));
        CHECK_EQ(get_real(weights, "seq_cost"), expected_config.weights().at(language, MetricId::SeqCost));
    }
    const TomlTable& engine = sub_table(config, "engine");
    const EngineConfig& expected_engine = expected_config.engine();
    CHECK_EQ(get_int(engine, "population_size"), static_cast<std::int64_t>(expected_engine.population_size()));
    CHECK_EQ(get_int(engine, "max_epochs"), static_cast<std::int64_t>(expected_engine.max_epochs()));
    CHECK_EQ(
        get_int(engine, "epoch_stagnation_limit"),
        static_cast<std::int64_t>(expected_engine.epoch_stagnation_limit()));
    CHECK_EQ(get_int(engine, "max_restarts"), static_cast<std::int64_t>(expected_engine.max_restarts()));

    const BaselineResult& baseline = expected.baseline();
    const TomlTable& baseline_table = sub_table(root, "baseline");
    const std::array<char, KEY_COUNT> baseline_raw = baseline.layout.raw_values();
    CHECK_EQ(layout_string(baseline_table), std::string(baseline_raw.begin(), baseline_raw.end()));
    expect_evaluation_matches(baseline_table, baseline.evaluation);
    CHECK_EQ(has_member(baseline_table, "rank"), baseline.rank.has_value());
    if (baseline.rank.has_value()) {
        CHECK_EQ(get_int(baseline_table, "rank"), static_cast<std::int64_t>(*baseline.rank));
    }

    const auto& candidates = as_array(member(root, "candidates"), "candidates");
    CHECK_EQ(candidates.size(), expected.ranked_candidates().size());
    REQUIRE_EQ(candidates.size(), expected.ranked_candidates().size());
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        const TomlTable& candidate = as_table(candidates[index], "candidate");
        const RankedCandidate& expected_candidate = expected.ranked_candidates()[index];
        const std::array<char, KEY_COUNT> candidate_raw = expected_candidate.candidate.layout.raw_values();
        CHECK_EQ(layout_string(candidate), std::string(candidate_raw.begin(), candidate_raw.end()));
        expect_evaluation_matches(candidate, expected_candidate.candidate.evaluation);
        CHECK_EQ(get_int(candidate, "rank"), static_cast<std::int64_t>(expected_candidate.rank));
    }
}

} // anonymous namespace

TEST_SUITE("cli-report") {

    TEST_CASE("the minimal bilingual example writes a complete versioned report in stable order") {
        TempDirectory temp;
        const auto report_path = temp.path() / L"report.toml";
        const ReportOutput report = run_success(
            arguments(CONFIG_EXAMPLE, FEATURES_EXAMPLE, report_path),
            report_path
        );

        CHECK_EQ(report.text.rfind("format_version = 1\n", 0), 0);
        CHECK_EQ(get_int(report.root, "format_version"), 1);

        const TomlTable& inputs = sub_table(report.root, "inputs");
        CHECK_EQ(get_string(inputs, "config_path"), "examples/minimal/config.toml");
        CHECK_EQ(get_string(inputs, "features_path"), "examples/minimal/features.toml");
        CHECK_EQ(get_string(inputs, "config_sha256"), CONFIG_SHA256);
        CHECK_EQ(get_string(inputs, "features_sha256"), FEATURES_SHA256);

        const TomlTable& search = sub_table(report.root, "search");
        CHECK_EQ(get_string(search, "seed"), "0");
        CHECK_EQ(get_string(search, "seed_source"), "default");
        CHECK_EQ(get_int(search, "evaluation_budget"), 4800);
        CHECK_EQ(get_string(search, "evaluation_budget_source"), "default");
        CHECK_EQ(get_int(search, "top_k"), 5);
        CHECK_EQ(get_string(search, "top_k_source"), "default");
        CHECK_EQ(get_real(search, "flaw_penalty"), 0.01);
        CHECK_EQ(get_string(search, "flaw_penalty_source"), "default");
        CHECK_EQ(get_int(search, "time_limit_ms"), 0);
        CHECK_EQ(get_string(search, "time_limit_ms_source"), "default");

        CHECK_EQ(
            scalar_keys(report.text, "[search]", "[summary]"),
            (std::vector<std::string>{
                "seed", "seed_source", "evaluation_budget", "evaluation_budget_source", "top_k", "top_k_source",
                "flaw_penalty", "flaw_penalty_source", "time_limit_ms", "time_limit_ms_source",
            }));
        const std::vector<std::string> summary_keys = scalar_keys(report.text, "[summary]", "[evaluations]");
        const std::vector<std::string> expected_summary_prefix{
            "stop_reason", "requested_k", "feasible_count", "epochs", "restarts",
            "archive_inserted_count", "archive_duplicate_count", "archive_evicted_count", "archive_truncated",
        };
        REQUIRE_GE(summary_keys.size(), expected_summary_prefix.size());
        for (std::size_t index = 0; index < expected_summary_prefix.size(); ++index) {
            CHECK_EQ(summary_keys[index], expected_summary_prefix[index]);
        }
        CHECK_LE(summary_keys.size(), expected_summary_prefix.size() + 1);
        if (summary_keys.size() > expected_summary_prefix.size()) {
            CHECK_EQ(summary_keys.back(), "best_loss");
        }
        CHECK_EQ(
            scalar_keys(report.text, "[timings]", "[config.layout]"),
            (std::vector<std::string>{
                "validation_problem_ms", "calibration_ms", "baseline_ms", "search_ms",
                "ranking_finalization_ms", "total_ms", "cli_elapsed_ms",
            }));

        // The default limits reject QWERTY and the default search budget finds no feasible candidate
        // in this tiny synthetic fixture. Zero feasible candidates is a successful run without a
        // candidates array, and the report must not pad it to the requested K.
        CHECK_EQ(get_int(sub_table(report.root, "summary"), "feasible_count"), 0);
        CHECK_FALSE(has_member(report.root, "candidates"));
        CHECK_EQ(report.text.find("\n[[candidates]]\n"), std::string::npos);
        check_summary_and_counts(report, 4800, 5, 0);
        check_full_config(report.root);
        check_calibration_section(report.root);
        check_stable_section_order(report.text, 0);

        const TomlTable& baseline = sub_table(report.root, "baseline");
        check_layout_is_qwerty(baseline);
        check_evaluation_block(baseline, report.root);
        CHECK_FALSE(get_bool(baseline, "feasible"));
        CHECK_FALSE(has_member(baseline, "rank"));
        CHECK_GT(get_int(baseline, "violation_count"), 0);
        const TomlTable& chinese = sub_table(baseline, "chinese");
        bool found_hand_imbalance = false;
        for (const TomlValue& veto_value : get_array(chinese, "vetoes")) {
            const TomlTable& veto = as_table(veto_value, "veto");
            if (get_string(veto, "rule") == "hand_usage_imbalance") {
                found_hand_imbalance = true;
                CHECK_EQ(get_real(veto, "actual"), doctest::Approx(0.3).epsilon(1e-9));
                CHECK_EQ(get_real(veto, "threshold"), doctest::Approx(0.025).epsilon(1e-12));
            }
        }
        CHECK(found_hand_imbalance);
    }

    TEST_CASE("a relaxed configuration makes qwerty feasible and rankable beside its candidates") {
        TempDirectory temp;
        const auto config_path = make_config_variant(
            temp.path(),
            "relaxed",
            relaxed_limits_config(read_text_file(CONFIG_EXAMPLE))
        );
        const auto report_path = temp.path() / L"report.toml";
        const ReportOutput report = run_success(
            arguments(config_path, FEATURES_EXAMPLE, report_path, {L"--budget", L"120", L"--top-k", L"3"}),
            report_path
        );

        const TomlTable& search = sub_table(report.root, "search");
        CHECK_EQ(get_int(search, "evaluation_budget"), 120);
        CHECK_EQ(get_string(search, "evaluation_budget_source"), "command-line");
        CHECK_EQ(get_int(search, "top_k"), 3);
        CHECK_EQ(get_string(search, "top_k_source"), "command-line");
        CHECK_EQ(get_string(search, "seed_source"), "default");
        CHECK_EQ(get_string(search, "flaw_penalty_source"), "default");
        CHECK_EQ(get_string(search, "time_limit_ms_source"), "default");

        const auto& candidates = as_array(member(report.root, "candidates"), "candidates");
        const TomlTable& summary = sub_table(report.root, "summary");
        CHECK_EQ(get_int(summary, "requested_k"), 3);
        CHECK_EQ(get_int(summary, "feasible_count"), 3);
        REQUIRE_EQ(candidates.size(), 3U);
        check_summary_and_counts(report, 120, 3, candidates.size());
        check_calibration_section(report.root);
        check_stable_section_order(report.text, candidates.size());

        const TomlTable& baseline = sub_table(report.root, "baseline");
        check_layout_is_qwerty(baseline);
        check_evaluation_block(baseline, report.root);
        CHECK(get_bool(baseline, "feasible"));
        CHECK_EQ(get_int(baseline, "violation_count"), 0);
        CHECK(has_member(baseline, "rank"));
        CHECK_GT(get_int(baseline, "rank"), 0);
        CHECK(get_array(sub_table(baseline, "chinese"), "vetoes").empty());
        CHECK(get_array(sub_table(baseline, "english"), "vetoes").empty());

        for (const TomlValue& candidate_value : candidates) {
            const TomlTable& candidate = as_table(candidate_value, "candidate");
            check_evaluation_block(candidate, report.root);
            CHECK(get_bool(candidate, "feasible"));
            CHECK_EQ(get_int(candidate, "violation_count"), 0);
            CHECK_GT(get_int(candidate, "rank"), 0);
        }
    }

    TEST_CASE("the derived real bilingual fixture yields a feasible baseline and ranked candidates") {
        TempDirectory temp;
        const auto report_path = temp.path() / L"real-report.toml";
        const ReportOutput report = run_success(
            arguments(
                REAL_CONFIG_EXAMPLE,
                REAL_FEATURES_EXAMPLE,
                report_path,
                {L"--budget", L"64", L"--top-k", L"3"}
            ),
            report_path
        );

        const TomlTable& inputs = sub_table(report.root, "inputs");
        CHECK_EQ(get_string(inputs, "config_path"), "examples/real-bilingual/config.toml");
        CHECK_EQ(get_string(inputs, "features_path"), "examples/real-bilingual/features.toml");
        CHECK_EQ(get_string(inputs, "config_sha256"), REAL_CONFIG_SHA256);
        CHECK_EQ(get_string(inputs, "features_sha256"), REAL_FEATURES_SHA256);

        const TomlTable& search = sub_table(report.root, "search");
        CHECK_EQ(get_string(search, "seed"), "0");
        CHECK_EQ(get_string(search, "seed_source"), "default");
        CHECK_EQ(get_int(search, "evaluation_budget"), 64);
        CHECK_EQ(get_string(search, "evaluation_budget_source"), "command-line");
        CHECK_EQ(get_int(search, "top_k"), 3);
        CHECK_EQ(get_string(search, "top_k_source"), "command-line");

        const TomlTable& summary = sub_table(report.root, "summary");
        CHECK_EQ(get_string(summary, "stop_reason"), "budget_exhausted");
        CHECK_EQ(get_int(summary, "requested_k"), 3);
        CHECK_EQ(get_int(summary, "feasible_count"), 3);
        CHECK_EQ(get_int(summary, "epochs"), 3);
        CHECK_EQ(get_int(summary, "restarts"), 0);
        CHECK_EQ(get_int(summary, "archive_inserted_count"), 64);
        CHECK_EQ(get_int(summary, "archive_duplicate_count"), 0);
        CHECK_EQ(get_real(summary, "best_loss"), doctest::Approx(1.0667810464269514).epsilon(1e-15));
        const TomlTable& evaluations = sub_table(report.root, "evaluations");
        CHECK_EQ(get_int(evaluations, "calibration"), 4096);
        CHECK_EQ(get_int(evaluations, "search"), 64);

        const auto& candidates = as_array(member(report.root, "candidates"), "candidates");
        REQUIRE_EQ(candidates.size(), 3U);
        check_summary_and_counts(report, 64, 3, candidates.size());
        check_calibration_section(report.root);
        check_stable_section_order(report.text, candidates.size());

        const TomlTable& baseline = sub_table(report.root, "baseline");
        check_layout_is_qwerty(baseline);
        check_evaluation_block(baseline, report.root);
        CHECK(get_bool(baseline, "feasible"));
        CHECK_EQ(get_int(baseline, "violation_count"), 0);
        CHECK_EQ(get_int(baseline, "rank"), 4);
        CHECK_EQ(get_real(baseline, "total_score"), doctest::Approx(1.9346751435345602).epsilon(1e-15));
        const std::vector<double> chinese_raw = get_reals(sub_table(baseline, "chinese"), "raw_costs");
        REQUIRE_EQ(chinese_raw.size(), 3U);
        CHECK_EQ(chinese_raw[0], doctest::Approx(4.240681142800627).epsilon(1e-15));
        CHECK_EQ(chinese_raw[1], doctest::Approx(1.6841312255969432).epsilon(1e-15));
        const std::vector<double> english_raw = get_reals(sub_table(baseline, "english"), "raw_costs");
        REQUIRE_EQ(english_raw.size(), 3U);
        CHECK_EQ(english_raw[0], doctest::Approx(3.988907992731669).epsilon(1e-15));
        CHECK_EQ(english_raw[1], doctest::Approx(1.4854388239182854).epsilon(1e-15));

        const std::array<double, 3> expected_scores{
            1.0667810464269514,
            1.3385833440533963,
            1.4040436493151802,
        };
        for (std::size_t index = 0; index < candidates.size(); ++index) {
            const TomlTable& candidate = as_table(candidates[index], "candidate");
            check_evaluation_block(candidate, report.root);
            CHECK(get_bool(candidate, "feasible"));
            CHECK_EQ(get_int(candidate, "violation_count"), 0);
            CHECK_EQ(get_int(candidate, "rank"), static_cast<std::int64_t>(index + 1));
            CHECK_EQ(get_real(candidate, "total_score"), doctest::Approx(expected_scores[index]).epsilon(1e-15));
        }

        RunRequest request = request_for(REAL_CONFIG_EXAMPLE, REAL_FEATURES_EXAMPLE);
        request.params.evaluation_budget = 64;
        request.params.top_k = 3;
        auto expected = clubmoss::run(request);
        REQUIRE(expected.has_value());
        cli::SearchOptionSources sources;
        sources.evaluation_budget = cli::OptionSource::CommandLine;
        sources.top_k = cli::OptionSource::CommandLine;
        expect_report_matches_run_result(report.root, *expected, REAL_CONFIG_EXAMPLE, REAL_FEATURES_EXAMPLE, sources);
    }

    TEST_CASE("zero feasible candidates still succeed and report the requested count and stop reason") {
        TempDirectory temp;
        const auto config_path = make_config_variant(
            temp.path(),
            "zero-feasible",
            zero_feasible_config(read_text_file(CONFIG_EXAMPLE))
        );
        const auto report_path = temp.path() / L"report.toml";
        const ReportOutput report = run_success(
            arguments(config_path, FEATURES_EXAMPLE, report_path, {L"--budget", L"64"}),
            report_path
        );

        const TomlTable& summary = sub_table(report.root, "summary");
        CHECK_EQ(get_int(summary, "requested_k"), 5);
        CHECK_EQ(get_int(summary, "feasible_count"), 0);
        CHECK(is_stop_reason(get_string(summary, "stop_reason")));
        CHECK_EQ(report.text.find("\n[[candidates]]\n"), std::string::npos);
        CHECK_FALSE(has_member(report.root, "candidates"));
        check_summary_and_counts(report, 64, 5, 0);
        check_calibration_section(report.root);
        check_stable_section_order(report.text, 0);

        const TomlTable& baseline = sub_table(report.root, "baseline");
        check_layout_is_qwerty(baseline);
        check_evaluation_block(baseline, report.root);
        CHECK_FALSE(get_bool(baseline, "feasible"));
        CHECK_FALSE(has_member(baseline, "rank"));
        CHECK_GT(get_int(baseline, "violation_count"), 0);
    }

    TEST_CASE("an enumerable space with insufficient candidates reports only the actual feasible layouts") {
        TempDirectory temp;
        const auto config_path = make_two_layout_config(temp.path());
        const auto report_path = temp.path() / L"report.toml";
        const ReportOutput report = run_success(
            arguments(config_path, FEATURES_EXAMPLE, report_path),
            report_path
        );

        const TomlTable& summary = sub_table(report.root, "summary");
        CHECK_EQ(get_int(summary, "requested_k"), 5);
        CHECK_EQ(get_int(summary, "feasible_count"), 2);
        CHECK_EQ(get_string(summary, "stop_reason"), "search_space_exhausted");
        CHECK_EQ(get_int(sub_table(report.root, "evaluations"), "search"), 2);
        CHECK_EQ(get_int(summary, "epochs"), 0);
        CHECK_EQ(get_int(summary, "restarts"), 0);
        CHECK_EQ(get_int(summary, "archive_inserted_count"), 2);
        CHECK_EQ(get_int(summary, "archive_duplicate_count"), 0);
        check_summary_and_counts(report, 4800, 5, 2);

        const auto& candidates = as_array(member(report.root, "candidates"), "candidates");
        REQUIRE_EQ(candidates.size(), 2U);
        std::vector<std::string> layouts;
        for (const TomlValue& candidate_value : candidates) {
            const TomlTable& candidate = as_table(candidate_value, "candidate");
            check_evaluation_block(candidate, report.root);
            CHECK(get_bool(candidate, "feasible"));
            CHECK_EQ(get_int(candidate, "violation_count"), 0);
            CHECK_GT(get_int(candidate, "rank"), 0);
            layouts.push_back(layout_string(candidate));
        }
        CHECK_NE(layouts[0], layouts[1]);
        const bool has_qwerty =
            layouts[0] == "QWERTYUIOPASDFGHJKL;ZXCVBNM,./"
            or layouts[1] == "QWERTYUIOPASDFGHJKL;ZXCVBNM,./";
        CHECK(has_qwerty);
        const bool has_swapped =
            layouts[0] == "QWERTYUIOPASDFGHJKL;XZCVBNM,./"
            or layouts[1] == "QWERTYUIOPASDFGHJKL;XZCVBNM,./";
        CHECK(has_swapped);
        CHECK_LT(get_int(as_table(candidates[0]), "rank"), get_int(as_table(candidates[1]), "rank"));

        const TomlTable& baseline = sub_table(report.root, "baseline");
        CHECK(get_bool(baseline, "feasible"));
        CHECK(has_member(baseline, "rank"));
        CHECK_GT(get_int(baseline, "rank"), 0);
        check_stable_section_order(report.text, 2);
        check_calibration_section(report.root);
    }

    TEST_CASE("command line search options override defaults and record each source") {
        TempDirectory temp;
        const auto config_path = make_two_layout_config(temp.path());
        const auto report_path = temp.path() / L"report.toml";
        const ReportOutput report = run_success(
            arguments(
                config_path,
                FEATURES_EXAMPLE,
                report_path,
                {
                    L"--seed=42",
                    L"--budget",
                    L"17",
                    L"--top-k=2",
                    L"--flaw-penalty",
                    L"0.5",
                    L"--time-limit-ms",
                    L"60000",
                }
            ),
            report_path
        );

        const TomlTable& search = sub_table(report.root, "search");
        CHECK_EQ(get_string(search, "seed"), "42");
        CHECK_EQ(get_string(search, "seed_source"), "command-line");
        CHECK_EQ(get_int(search, "evaluation_budget"), 17);
        CHECK_EQ(get_string(search, "evaluation_budget_source"), "command-line");
        CHECK_EQ(get_int(search, "top_k"), 2);
        CHECK_EQ(get_string(search, "top_k_source"), "command-line");
        CHECK_EQ(get_real(search, "flaw_penalty"), 0.5);
        CHECK_EQ(get_string(search, "flaw_penalty_source"), "command-line");
        CHECK_EQ(get_int(search, "time_limit_ms"), 60000);
        CHECK_EQ(get_string(search, "time_limit_ms_source"), "command-line");

        const TomlTable& summary = sub_table(report.root, "summary");
        CHECK_EQ(get_int(summary, "requested_k"), 2);
        CHECK_EQ(get_int(summary, "feasible_count"), 2);
        CHECK_EQ(get_string(summary, "stop_reason"), "search_space_exhausted");
        CHECK_EQ(get_int(sub_table(report.root, "evaluations"), "search"), 2);
        check_summary_and_counts(report, 17, 2, 2);
    }

    TEST_CASE("partial overrides keep default sources for untouched options") {
        TempDirectory temp;
        const auto config_path = make_two_layout_config(temp.path());
        const auto report_path = temp.path() / L"report.toml";
        const ReportOutput report = run_success(
            arguments(config_path, FEATURES_EXAMPLE, report_path, {L"--budget=9"}),
            report_path
        );

        const TomlTable& search = sub_table(report.root, "search");
        CHECK_EQ(get_int(search, "evaluation_budget"), 9);
        CHECK_EQ(get_string(search, "evaluation_budget_source"), "command-line");
        CHECK_EQ(get_string(search, "seed"), "0");
        CHECK_EQ(get_string(search, "seed_source"), "default");
        CHECK_EQ(get_int(search, "top_k"), 5);
        CHECK_EQ(get_string(search, "top_k_source"), "default");
        CHECK_EQ(get_real(search, "flaw_penalty"), 0.01);
        CHECK_EQ(get_string(search, "flaw_penalty_source"), "default");
        CHECK_EQ(get_int(search, "time_limit_ms"), 0);
        CHECK_EQ(get_string(search, "time_limit_ms_source"), "default");
    }

    TEST_CASE("repeated runs produce identical reports apart from timing fields") {
        TempDirectory temp;
        const auto first_path = temp.path() / L"first.toml";
        const auto second_path = temp.path() / L"second.toml";
        const ReportOutput first = run_success(
            arguments(CONFIG_EXAMPLE, FEATURES_EXAMPLE, first_path),
            first_path
        );
        const ReportOutput second = run_success(
            arguments(CONFIG_EXAMPLE, FEATURES_EXAMPLE, second_path),
            second_path
        );
        CHECK_EQ(report_without_timing(first.text), report_without_timing(second.text));
    }

    TEST_CASE("canonical-equivalent array-of-tables features produce the same report apart from input identity") {
        TempDirectory temp;
        std::string features_text = read_text_file(FEATURES_EXAMPLE);
        features_text = replace_once(
            std::move(features_text),
            "entries = [\n    { keys = [\"H\", \"A\", \"O\"], count = 1 },\n]",
            "[[chinese.trigram_counts.entries]]\nkeys = [\"H\", \"A\", \"O\"]\ncount = 1"
        );
        const auto variant_path = temp.path() / L"variant-features.toml";
        write_text_file(variant_path, features_text);
        const auto variant_report_path = temp.path() / L"variant.toml";
        const auto base_report_path = temp.path() / L"base.toml";
        const ReportOutput variant = run_success(
            arguments(CONFIG_EXAMPLE, variant_path, variant_report_path),
            variant_report_path
        );
        const ReportOutput base = run_success(
            arguments(CONFIG_EXAMPLE, FEATURES_EXAMPLE, base_report_path),
            base_report_path
        );

        const std::string variant_without_identity = report_without_keys(
            report_without_timing(variant.text),
            {"features_path", "features_sha256"}
        );
        const std::string base_without_identity = report_without_keys(
            report_without_timing(base.text),
            {"features_path", "features_sha256"}
        );
        CHECK_EQ(variant_without_identity, base_without_identity);
        CHECK_NE(get_string(sub_table(variant.root, "inputs"), "features_sha256"), FEATURES_SHA256);
    }

    TEST_CASE("the report mirrors the public RunResult field for field") {
        TempDirectory temp;
        const auto config_path = make_two_layout_config(temp.path());
        const auto report_path = temp.path() / L"oracle.toml";
        auto expected = clubmoss::run(request_for(config_path, std::filesystem::path{FEATURES_EXAMPLE}));
        REQUIRE(expected.has_value());
        const ReportOutput report = run_success(
            arguments(config_path, FEATURES_EXAMPLE, report_path),
            report_path
        );
        expect_report_matches_run_result(report.root, *expected, config_path, std::filesystem::path{FEATURES_EXAMPLE});
    }

    TEST_CASE("unicode input and report paths are read and recorded as utf-8") {
        TempDirectory temp;
        const auto directory = temp.path() / L"中文 输入";
        REQUIRE(std::filesystem::create_directories(directory));
        const auto config_path = directory / L"配置 文件.toml";
        const auto features_path = directory / L"特征 文件.toml";
        write_text_file(config_path, read_text_file(CONFIG_EXAMPLE));
        write_text_file(features_path, read_text_file(FEATURES_EXAMPLE));
        const auto report_path = directory / L"报告 输出.toml";
        const ReportOutput report = run_success(arguments(config_path, features_path, report_path), report_path);

        const auto utf8_path = [](const std::filesystem::path& path) {
            const std::u8string value = path.u8string();
            return std::string(reinterpret_cast<const char*>(value.data()), value.size());
        };
        const TomlTable& inputs = sub_table(report.root, "inputs");
        CHECK_EQ(get_string(inputs, "config_path"), utf8_path(config_path));
        CHECK_EQ(get_string(inputs, "features_path"), utf8_path(features_path));
        CHECK_EQ(get_string(inputs, "config_sha256"), CONFIG_SHA256);
        CHECK_EQ(get_string(inputs, "features_sha256"), FEATURES_SHA256);
        CHECK(std::filesystem::exists(report_path));
        std::size_t entries = 0;
        for (const auto& entry : std::filesystem::directory_iterator{directory}) {
            (void)entry;
            ++entries;
        }
        CHECK_EQ(entries, 3U);
    }

    TEST_CASE("seeds are recorded as decimal strings across the uint64 range") {
        TempDirectory temp;
        const auto config_path = make_two_layout_config(temp.path());
        const auto report_path = temp.path() / L"report.toml";
        const ReportOutput report = run_success(
            arguments(config_path, FEATURES_EXAMPLE, report_path, {L"--seed", L"18446744073709551615"}),
            report_path
        );

        const TomlTable& search = sub_table(report.root, "search");
        CHECK_EQ(get_string(search, "seed"), "18446744073709551615");
        CHECK_EQ(get_string(search, "seed_source"), "command-line");
        CHECK_EQ(get_int(sub_table(report.root, "summary"), "feasible_count"), 2);
    }

}
