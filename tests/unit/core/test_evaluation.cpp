#include <doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

#include "_test_evaluation_helpers.hpp"
#include "_test_fixture_helpers.hpp"
#include "core/calibration.hpp"
#include "core/config.hpp"
#include "core/errors.hpp"
#include "core/evaluation.hpp"
#include "core/layout.hpp"
#include "core/metric.hpp"
#include "core/numeric.hpp"
#include "core/problem.hpp"

namespace {

using namespace clubmoss;
using namespace clubmoss::testing;

auto rejected_layout() -> Layout {
    auto values = Layout::qwerty().values();
    std::swap(values[28], values[29]);
    return *Layout::from_values(values);
}

auto zone_rejected_layout() -> Layout {
    auto values = Layout::qwerty().values();
    std::swap(values[0], values[20]);
    return *Layout::from_values(values);
}

auto key_sequence(std::initializer_list<char> raw) -> std::vector<KeyVal> {
    std::vector<KeyVal> keys;
    for (const char symbol : raw) {
        keys.push_back(KeyVal::from_raw(symbol));
    }
    return keys;
}

auto topk_features() -> BilingualFeatures {
    BilingualFeatures features = evaluation_features();
    features.chinese.bigram_counts = make_gram_table({
        gram({"A", "B"}, 4),
        gram({"B", "A"}, 2),
        gram({"A", "C"}, 2),
        gram({"C", "A"}, 1),
        gram({"B", "C"}, 1),
        gram({"C", "B"}, 1),
    });
    features.chinese.trigram_counts = make_gram_table({
        gram({"A", "B", "C"}, 4),
        gram({"A", "C", "A"}, 3),
        gram({"B", "A", "C"}, 2),
        gram({"C", "B", "A"}, 2),
        gram({"A", "C", "B"}, 1),
    });
    return features;
}

auto topk_config() -> ConfigDraft {
    ConfigDraft config = evaluation_config();
    config.metric.pain_levels = {};
    config.metric.pain_levels[10][24] = 1;
    config.metric.pain_levels[24][10] = 2;
    config.metric.pain_levels[10][22] = 3;
    config.metric.pain_levels[22][10] = 4;
    config.metric.pain_levels[24][22] = 2;
    config.metric.pain_levels[22][24] = 2;
    config.metric.pain_levels[22][12] = 1;
    config.metric.pain_levels[12][22] = 2;
    config.limits.top_k_ngrams = 3;
    config.limits.allowed_pain_level = 2;
    return config;
}

auto topk_problem() -> Problem {
    auto problem = build_problem(topk_features(), topk_config());
    REQUIRE(problem.has_value());
    return std::move(*problem);
}

auto rounded_usage_features() -> BilingualFeatures {
    BilingualFeatures features = evaluation_features();
    features.chinese.char_counts = make_char_table({{'A', 11}, {'B', 8}, {'C', 6}, {'D', 1}});
    features.chinese.pair_counts = make_gram_table({gram({" ", " "}, 1)});
    features.english.pair_counts = make_gram_table({gram({" ", " "}, 1)});
    return features;
}

auto rounded_movement_features() -> BilingualFeatures {
    BilingualFeatures features = evaluation_features();
    features.chinese.pair_counts = make_gram_table({
        gram({"A", "B"}, 1),
        gram({" ", " "}, 2),
    });
    features.english.pair_counts = make_gram_table({gram({" ", " "}, 1)});
    return features;
}

auto rounded_movement_config() -> ConfigDraft {
    ConfigDraft config = evaluation_config();
    config.metric.fingers[10] = std::to_underlying(Finger::LeftIndex);
    config.metric.fingers[24] = std::to_underlying(Finger::LeftMiddle);
    config.metric.coordinates[10] = {1.0, 0.0};
    config.metric.coordinates[24] = {1.0, 1.0};
    config.metric.finger_bases.fill({0.0, 0.0});
    return config;
}

} // anonymous namespace

TEST_SUITE("evaluation") {

    TEST_CASE("evaluation reports hand-calculated bilingual raw normalized contribution and total values") {
        const Problem problem = evaluation_problem();
        const Calibration calibration = evaluation_calibration(problem);
        const Layout qwerty = Layout::qwerty();
        const auto result = evaluate(problem, calibration, qwerty);
        REQUIRE(result.has_value());
        const Evaluation& evaluation = *result;

        const auto chinese_raw = compute_raw_costs(problem, qwerty, Language::Chinese);
        const auto english_raw = compute_raw_costs(problem, qwerty, Language::English);
        REQUIRE(chinese_raw.has_value());
        REQUIRE(english_raw.has_value());
        CHECK_EQ(evaluation.raw_costs[0], *chinese_raw);
        CHECK_EQ(evaluation.raw_costs[1], *english_raw);
        CHECK_EQ(evaluation.raw_costs[0].key_cost, doctest::Approx(3.0));
        CHECK_EQ(evaluation.raw_costs[0].dis_cost, doctest::Approx(1.0));
        CHECK_EQ(evaluation.raw_costs[0].seq_cost, doctest::Approx(4.0));
        CHECK_EQ(evaluation.raw_costs[1].key_cost, doctest::Approx(3.0));
        CHECK_EQ(evaluation.raw_costs[1].dis_cost, doctest::Approx(1.0));
        CHECK_EQ(evaluation.raw_costs[1].seq_cost, doctest::Approx(3.0));
        CHECK_EQ(evaluation.raw_at(Language::Chinese, MetricId::SeqCost), doctest::Approx(4.0));
        CHECK_EQ(evaluation.raw_at(Language::English, MetricId::DisCost), doctest::Approx(1.0));

        const std::array<fp, METRIC_SLOT_COUNT> expected_normalized{0.5, 0.25, 0.5, 0.25, 0.5, 0.5};
        const std::array<fp, METRIC_SLOT_COUNT> expected_contributions{0.25, 0.075, 0.1, 0.0625, 0.25, 0.0};
        for (uz index = 0; index < METRIC_SLOT_COUNT; ++index) {
            CHECK_EQ(evaluation.normalized[index].unclamped, doctest::Approx(expected_normalized[index]));
            CHECK_EQ(evaluation.normalized[index].normalized, doctest::Approx(expected_normalized[index]));
            CHECK_EQ(evaluation.normalized[index].clamp_count, 0uz);
            CHECK_EQ(evaluation.contributions[index], doctest::Approx(expected_contributions[index]));
        }
        CHECK_EQ(
            evaluation.normalized_at(MetricSlot{Language::Chinese, MetricId::DisCost}).normalized,
            doctest::Approx(0.25)
        );
        CHECK_EQ(
            evaluation.contributions.at(slot_of(Language::Chinese, MetricId::SeqCost)),
            doctest::Approx(0.1)
        );
        CHECK_EQ(evaluation.contribution_at(Language::Chinese, MetricId::KeyCost), doctest::Approx(0.25));
        CHECK_EQ(evaluation.contribution_at(Language::English, MetricId::SeqCost), 0.0);
        CHECK_EQ(evaluation.normalized_at(Language::English, MetricId::SeqCost).normalized, doctest::Approx(0.5));

        fp contribution_sum = 0.0;
        for (const fp contribution : evaluation.contributions) {
            contribution_sum += contribution;
        }
        CHECK_EQ(evaluation.total_score, contribution_sum);
        CHECK_EQ(evaluation.total_score, doctest::Approx(0.7375));
        CHECK(evaluation.vetoes[0].violations.empty());
        CHECK(evaluation.vetoes[1].violations.empty());
        CHECK_EQ(evaluation.vetoes[0].violation_count(), 0uz);
        CHECK_EQ(evaluation.vetoes[1].violation_count(), 0uz);
        CHECK_EQ(evaluation.violation_count, 0uz);
        CHECK(evaluation.feasible);
    }

    TEST_CASE("normalization clamps nonconstant out-of-range values and records each clamp") {
        const Problem problem = evaluation_problem();
        Calibration calibration = evaluation_calibration(problem);
        calibration.slots[slot_of(Language::Chinese, MetricId::KeyCost)].range =
            MetricRange{.basis = RangeBasis::Analytic, .min = 0.0, .max = 2.0};
        calibration.slots[slot_of(Language::Chinese, MetricId::DisCost)].range =
            MetricRange{.basis = RangeBasis::Searched, .min = 1.0, .max = 4.0};
        calibration.slots[slot_of(Language::Chinese, MetricId::SeqCost)].range =
            MetricRange{.basis = RangeBasis::Searched, .min = 2.0, .max = 4.0};
        calibration.slots[slot_of(Language::English, MetricId::KeyCost)].range =
            MetricRange{.basis = RangeBasis::Analytic, .min = 4.0, .max = 6.0};

        const auto result = evaluate(problem, calibration, Layout::qwerty());
        REQUIRE(result.has_value());
        const Evaluation& evaluation = *result;

        const std::array<NormalizedValue, METRIC_SLOT_COUNT> expected{{
            {.unclamped = 1.5, .normalized = 1.0, .clamp_count = 1},
            {.unclamped = 0.0, .normalized = 0.0, .clamp_count = 0},
            {.unclamped = 1.0, .normalized = 1.0, .clamp_count = 0},
            {.unclamped = -0.5, .normalized = 0.0, .clamp_count = 1},
            {.unclamped = 0.5, .normalized = 0.5, .clamp_count = 0},
            {.unclamped = 0.5, .normalized = 0.5, .clamp_count = 0},
        }};
        for (uz index = 0; index < METRIC_SLOT_COUNT; ++index) {
            CHECK_EQ(evaluation.normalized[index].unclamped, doctest::Approx(expected[index].unclamped));
            CHECK_EQ(evaluation.normalized[index].normalized, doctest::Approx(expected[index].normalized));
            CHECK_EQ(evaluation.normalized[index].clamp_count, expected[index].clamp_count);
        }

        const std::array<fp, METRIC_SLOT_COUNT> expected_contributions{0.5, 0.0, 0.2, 0.0, 0.25, 0.0};
        for (uz index = 0; index < METRIC_SLOT_COUNT; ++index) {
            CHECK_EQ(evaluation.contributions[index], doctest::Approx(expected_contributions[index]));
        }
        CHECK_EQ(evaluation.total_score, doctest::Approx(0.95));
        CHECK_EQ(evaluation.violation_count, 0uz);
        CHECK(evaluation.feasible);
    }

    TEST_CASE("constant ranges normalize within tolerance and reject deviations") {
        const Problem problem = evaluation_problem();

        SUBCASE("raw at the constant yields zero normalized value and contribution") {
            Calibration calibration = evaluation_calibration(problem);
            calibration.slots[slot_of(Language::Chinese, MetricId::KeyCost)].range =
                MetricRange{.basis = RangeBasis::Constant, .min = 3.0, .max = 3.0};
            const auto result = evaluate(problem, calibration, Layout::qwerty());
            REQUIRE(result.has_value());
            CHECK_EQ(result->normalized[0].unclamped, 0.0);
            CHECK_EQ(result->normalized[0].normalized, 0.0);
            CHECK_EQ(result->normalized[0].clamp_count, 0uz);
            CHECK_EQ(result->contributions[0], 0.0);
            CHECK_EQ(result->total_score, doctest::Approx(0.4875));
            CHECK(result->feasible);
        }

        SUBCASE("raw within tolerance of the constant contributes zero") {
            Calibration calibration = evaluation_calibration(problem);
            calibration.slots[slot_of(Language::Chinese, MetricId::KeyCost)].range =
                MetricRange{.basis = RangeBasis::Constant, .min = 3.0 + 5e-10, .max = 3.0 + 5e-10};
            const auto result = evaluate(problem, calibration, Layout::qwerty());
            REQUIRE(result.has_value());
            CHECK_EQ(result->normalized[0].unclamped, 0.0);
            CHECK_EQ(result->normalized[0].normalized, 0.0);
            CHECK_EQ(result->normalized[0].clamp_count, 0uz);
            CHECK_EQ(result->contributions[0], 0.0);
            CHECK_EQ(result->total_score, doctest::Approx(0.4875));
            CHECK(result->feasible);
        }

        SUBCASE("raw outside tolerance returns calibration mismatch") {
            Calibration calibration = evaluation_calibration(problem);
            calibration.slots[slot_of(Language::Chinese, MetricId::KeyCost)].range =
                MetricRange{.basis = RangeBasis::Constant, .min = 3.0 + 1e-6, .max = 3.0 + 1e-6};
            const auto result = evaluate(problem, calibration, Layout::qwerty());
            REQUIRE_FALSE(result.has_value());
            CHECK_EQ(result.error().category, CoreErrorCategory::CalibrationMismatch);
            CHECK_EQ(result.error().code, CoreErrorCode::ConstantRangeDeviation);
            CHECK_EQ(result.error().context.field_path, std::string{"calibration"});
            REQUIRE(result.error().context.slot.has_value());
            CHECK_EQ(*result.error().context.slot, (MetricSlot{Language::Chinese, MetricId::KeyCost}));
        }

        SUBCASE("zero-weight slots still enforce constant-range consistency") {
            Calibration calibration = evaluation_calibration(problem);
            calibration.slots[slot_of(Language::English, MetricId::SeqCost)].range =
                MetricRange{.basis = RangeBasis::Constant, .min = 0.0, .max = 0.0};
            const auto result = evaluate(problem, calibration, Layout::qwerty());
            REQUIRE_FALSE(result.has_value());
            CHECK_EQ(result.error().category, CoreErrorCategory::CalibrationMismatch);
            CHECK_EQ(result.error().code, CoreErrorCode::ConstantRangeDeviation);
            REQUIRE(result.error().context.slot.has_value());
            CHECK_EQ(*result.error().context.slot, (MetricSlot{Language::English, MetricId::SeqCost}));
        }
    }

    TEST_CASE("numeric tolerance accepts boundary values and rejects larger differences") {
        CHECK(within_tolerance(1.0, 1.0 + 1e-9));
        CHECK(within_tolerance(0.0, 1e-9));
        CHECK(within_tolerance(1.0 + 5e-10, 1.0));
        CHECK_FALSE(within_tolerance(0.0, 1.0001e-9));
        CHECK_FALSE(within_tolerance(1.0, 1.0 + 1e-6));
    }

    TEST_CASE("evaluate accepts the frozen calibration produced by calibrate for the same problem") {
        const Problem problem = evaluation_problem();
        const auto calibration = calibrate(problem);
        REQUIRE(calibration.has_value());
        CHECK_EQ(calibration->domain_id, problem.calibration_domain_id());
        const auto result = evaluate(problem, *calibration, Layout::qwerty());
        REQUIRE(result.has_value());
        fp contribution_sum = 0.0;
        for (uz index = 0; index < METRIC_SLOT_COUNT; ++index) {
            const NormalizedValue& normalized = result->normalized[index];
            CHECK_GE(normalized.normalized, 0.0);
            CHECK_LE(normalized.normalized, 1.0);
            CHECK_LE(normalized.clamp_count, 1uz);
            contribution_sum += result->contributions[index];
        }
        CHECK_EQ(result->total_score, contribution_sum);
        CHECK_EQ(result->violation_count, 0uz);
        CHECK(result->feasible);
    }

    TEST_CASE("evaluation rejects calibration from another domain before checking the layout") {
        const Problem problem = evaluation_problem();
        ConfigDraft other_config = evaluation_config();
        other_config.metric.key_costs[10] += 0.5;
        const auto other_problem = build_problem(evaluation_features(), other_config);
        REQUIRE(other_problem.has_value());
        CHECK_NE(other_problem->calibration_domain_id(), problem.calibration_domain_id());
        const Calibration other_calibration = evaluation_calibration(*other_problem);

        const auto valid_layout_result = evaluate(problem, other_calibration, Layout::qwerty());
        REQUIRE_FALSE(valid_layout_result.has_value());
        CHECK_EQ(valid_layout_result.error().category, CoreErrorCategory::CalibrationMismatch);
        CHECK_EQ(valid_layout_result.error().code, CoreErrorCode::CalibrationDomainMismatch);
        CHECK_EQ(valid_layout_result.error().context.field_path, std::string{"calibration"});

        const auto invalid_layout_result = evaluate(problem, other_calibration, rejected_layout());
        REQUIRE_FALSE(invalid_layout_result.has_value());
        CHECK_EQ(invalid_layout_result.error().category, CoreErrorCategory::CalibrationMismatch);
        CHECK_EQ(invalid_layout_result.error().code, CoreErrorCode::CalibrationDomainMismatch);
    }

    TEST_CASE("evaluation rejects missing or misplaced calibration slots") {
        const Problem problem = evaluation_problem();
        Calibration calibration = evaluation_calibration(problem);
        std::swap(calibration.slots[0], calibration.slots[1]);
        const auto result = evaluate(problem, calibration, Layout::qwerty());
        REQUIRE_FALSE(result.has_value());
        CHECK_EQ(result.error().category, CoreErrorCategory::CalibrationMismatch);
        CHECK_EQ(result.error().code, CoreErrorCode::CalibrationSlotMissing);
        CHECK_EQ(result.error().context.field_path, std::string{"calibration"});
        REQUIRE(result.error().context.slot.has_value());
        CHECK_EQ(*result.error().context.slot, (MetricSlot{Language::Chinese, MetricId::KeyCost}));
    }

    TEST_CASE("evaluation rejects malformed calibration ranges") {
        const Problem problem = evaluation_problem();
        const auto expect_invalid = [&problem](const Calibration& calibration, const MetricSlot expected) {
            const auto result = evaluate(problem, calibration, Layout::qwerty());
            REQUIRE_FALSE(result.has_value());
            CHECK_EQ(result.error().category, CoreErrorCategory::CalibrationMismatch);
            CHECK_EQ(result.error().code, CoreErrorCode::CalibrationRangeInvalid);
            CHECK_EQ(result.error().context.field_path, std::string{"calibration"});
            REQUIRE(result.error().context.slot.has_value());
            CHECK_EQ(*result.error().context.slot, expected);
        };

        SUBCASE("an inverted interval is invalid") {
            Calibration calibration = evaluation_calibration(problem);
            calibration.slots[slot_of(Language::Chinese, MetricId::DisCost)].range =
                MetricRange{.basis = RangeBasis::Searched, .min = 3.0, .max = 2.0};
            expect_invalid(calibration, MetricSlot{Language::Chinese, MetricId::DisCost});
        }

        SUBCASE("a non-finite lower endpoint is invalid") {
            Calibration calibration = evaluation_calibration(problem);
            calibration.slots[slot_of(Language::English, MetricId::KeyCost)].range =
                MetricRange{
                    .basis = RangeBasis::Analytic,
                    .min = std::numeric_limits<fp>::quiet_NaN(),
                    .max = 12.0,
                };
            expect_invalid(calibration, MetricSlot{Language::English, MetricId::KeyCost});
        }

        SUBCASE("a non-finite upper endpoint is invalid") {
            Calibration calibration = evaluation_calibration(problem);
            calibration.slots[slot_of(Language::Chinese, MetricId::SeqCost)].range =
                MetricRange{
                    .basis = RangeBasis::Searched,
                    .min = 0.0,
                    .max = std::numeric_limits<fp>::infinity(),
                };
            expect_invalid(calibration, MetricSlot{Language::Chinese, MetricId::SeqCost});
        }

        SUBCASE("a constant basis requires equal endpoints") {
            Calibration calibration = evaluation_calibration(problem);
            calibration.slots[slot_of(Language::English, MetricId::DisCost)].range =
                MetricRange{.basis = RangeBasis::Constant, .min = 0.5, .max = 2.5};
            expect_invalid(calibration, MetricSlot{Language::English, MetricId::DisCost});
        }

        SUBCASE("an analytic range requires a positive span") {
            Calibration calibration = evaluation_calibration(problem);
            calibration.slots[slot_of(Language::Chinese, MetricId::KeyCost)].range =
                MetricRange{.basis = RangeBasis::Analytic, .min = 3.0, .max = 3.0};
            expect_invalid(calibration, MetricSlot{Language::Chinese, MetricId::KeyCost});
        }

    }

    TEST_CASE("degenerate searched ranges clamp without treating them as constant") {
        const Problem problem = evaluation_problem();
        const Calibration base = evaluation_calibration(problem);

        SUBCASE("a raw value at the sampled point normalizes to zero") {
            Calibration calibration = base;
            calibration.slots[slot_of(Language::Chinese, MetricId::KeyCost)].range =
                MetricRange{.basis = RangeBasis::Searched, .min = 3.0, .max = 3.0};
            const auto result = evaluate(problem, calibration, Layout::qwerty());
            REQUIRE(result.has_value());
            CHECK_EQ(result->normalized[0].unclamped, 0.0);
            CHECK_EQ(result->normalized[0].normalized, 0.0);
            CHECK_EQ(result->normalized[0].clamp_count, 0uz);
            CHECK_EQ(result->contributions[0], 0.0);
            CHECK(result->feasible);
        }

        SUBCASE("a raw value within tolerance of the sampled point normalizes to zero") {
            Calibration calibration = base;
            calibration.slots[slot_of(Language::Chinese, MetricId::KeyCost)].range =
                MetricRange{.basis = RangeBasis::Searched, .min = 3.0 + 5e-10, .max = 3.0 + 5e-10};
            const auto result = evaluate(problem, calibration, Layout::qwerty());
            REQUIRE(result.has_value());
            CHECK_EQ(result->normalized[0].normalized, 0.0);
            CHECK_EQ(result->normalized[0].clamp_count, 0uz);
            CHECK_EQ(result->contributions[0], 0.0);
            CHECK(result->feasible);
        }

        SUBCASE("a raw value above the sampled point clamps to one") {
            Calibration calibration = base;
            calibration.slots[slot_of(Language::Chinese, MetricId::KeyCost)].range =
                MetricRange{.basis = RangeBasis::Searched, .min = 1.0, .max = 1.0};
            const auto result = evaluate(problem, calibration, Layout::qwerty());
            REQUIRE(result.has_value());
            CHECK_EQ(result->normalized[0].normalized, 1.0);
            CHECK_EQ(result->normalized[0].clamp_count, 1uz);
            CHECK_EQ(result->contributions[0], doctest::Approx(0.5));
            CHECK_EQ(result->total_score, doctest::Approx(0.9875));
            CHECK(result->feasible);
        }

        SUBCASE("a raw value below the sampled point clamps to zero") {
            Calibration calibration = base;
            calibration.slots[slot_of(Language::Chinese, MetricId::DisCost)].range =
                MetricRange{.basis = RangeBasis::Searched, .min = 2.0, .max = 2.0};
            const auto result = evaluate(problem, calibration, Layout::qwerty());
            REQUIRE(result.has_value());
            CHECK_EQ(result->normalized[1].normalized, 0.0);
            CHECK_EQ(result->normalized[1].clamp_count, 1uz);
            CHECK_EQ(result->contributions[1], 0.0);
            CHECK(result->feasible);
        }
    }

    TEST_CASE("evaluation rejects layouts outside the problem plan") {
        const Problem problem = evaluation_problem();
        const Calibration calibration = evaluation_calibration(problem);

        SUBCASE("a changed fixed key reports the first structural mismatch") {
            const auto result = evaluate(problem, calibration, rejected_layout());
            REQUIRE_FALSE(result.has_value());
            CHECK_EQ(result.error().category, CoreErrorCategory::InvalidLayout);
            CHECK_EQ(result.error().code, CoreErrorCode::LayoutNotAccepted);
            CHECK_EQ(result.error().context.field_path, std::string{"layout"});
            CHECK_EQ(result.error().context.zone_index, std::nullopt);
            REQUIRE(result.error().context.position.has_value());
            CHECK_EQ(*result.error().context.position, KeyPos::from_index(28));
            REQUIRE(result.error().context.value.has_value());
            CHECK_EQ(result.error().context.value->raw(), '/');
        }

        SUBCASE("a foreign zone value reports the zone and position") {
            const auto result = evaluate(problem, calibration, zone_rejected_layout());
            REQUIRE_FALSE(result.has_value());
            CHECK_EQ(result.error().category, CoreErrorCategory::InvalidLayout);
            CHECK_EQ(result.error().code, CoreErrorCode::LayoutNotAccepted);
            CHECK_EQ(result.error().context.field_path, std::string{"layout"});
            REQUIRE(result.error().context.zone_index.has_value());
            CHECK_EQ(*result.error().context.zone_index, 0uz);
            REQUIRE(result.error().context.position.has_value());
            CHECK_EQ(*result.error().context.position, KeyPos::from_index(0));
            REQUIRE(result.error().context.value.has_value());
            CHECK_EQ(result.error().context.value->raw(), 'Z');
        }
    }

    TEST_CASE("finger usage veto applies only to non-thumb fingers and strictly beyond the limit") {
        SUBCASE("equal to the limit passes") {
            ConfigDraft config = evaluation_config();
            config.limits.finger_use_limits[std::to_underlying(Finger::LeftIndex)] = 0.75;
            config.limits.finger_use_limits[std::to_underlying(Finger::RightIndex)] = 0.25;
            config.limits.finger_use_limits[std::to_underlying(Finger::RightMiddle)] = 1.0;
            const auto problem = build_problem(evaluation_features(), config);
            REQUIRE(problem.has_value());
            const auto result = evaluate(*problem, evaluation_calibration(*problem), Layout::qwerty());
            REQUIRE(result.has_value());
            CHECK(result->vetoes[0].violations.empty());
            CHECK(result->vetoes[1].violations.empty());
            CHECK_EQ(result->violation_count, 0uz);
            CHECK(result->feasible);
        }

        SUBCASE("beyond the limit reports finger actual and threshold in the Chinese report") {
            ConfigDraft config = evaluation_config();
            config.limits.finger_use_limits[std::to_underlying(Finger::LeftIndex)] = 0.75 - 5e-10;
            const auto problem = build_problem(evaluation_features(), config);
            REQUIRE(problem.has_value());
            const auto result = evaluate(*problem, evaluation_calibration(*problem), Layout::qwerty());
            REQUIRE(result.has_value());
            const Evaluation& evaluation = *result;
            CHECK_FALSE(evaluation.feasible);
            CHECK_EQ(evaluation.violation_count, 1uz);
            CHECK_EQ(evaluation.vetoes[1].violations.size(), 0uz);
            REQUIRE_EQ(evaluation.vetoes[0].violations.size(), 1uz);
            const VetoViolation& violation = evaluation.vetoes[0].violations.front();
            CHECK_EQ(violation.rule, VetoRule::FingerUsage);
            REQUIRE(violation.finger.has_value());
            CHECK_EQ(*violation.finger, Finger::LeftIndex);
            CHECK(violation.keys.empty());
            CHECK_EQ(violation.actual, doctest::Approx(0.75));
            CHECK_EQ(violation.threshold, config.limits.finger_use_limits[std::to_underlying(Finger::LeftIndex)]);
            CHECK_EQ(evaluation.raw_costs[0].key_cost, doctest::Approx(3.0));
            CHECK_EQ(evaluation.total_score, doctest::Approx(0.7375));
        }

        SUBCASE("beyond the limit reports finger actual and threshold in the English report") {
            ConfigDraft config = evaluation_config();
            config.limits.finger_use_limits[std::to_underlying(Finger::RightMiddle)] = 1.0 - 5e-10;
            const auto problem = build_problem(evaluation_features(), config);
            REQUIRE(problem.has_value());
            const auto result = evaluate(*problem, evaluation_calibration(*problem), Layout::qwerty());
            REQUIRE(result.has_value());
            const Evaluation& evaluation = *result;
            CHECK_FALSE(evaluation.feasible);
            CHECK_EQ(evaluation.violation_count, 1uz);
            CHECK_EQ(evaluation.vetoes[0].violations.size(), 0uz);
            REQUIRE_EQ(evaluation.vetoes[1].violations.size(), 1uz);
            const VetoViolation& violation = evaluation.vetoes[1].violations.front();
            CHECK_EQ(violation.rule, VetoRule::FingerUsage);
            REQUIRE(violation.finger.has_value());
            CHECK_EQ(*violation.finger, Finger::RightMiddle);
            CHECK(violation.keys.empty());
            CHECK_EQ(violation.actual, doctest::Approx(1.0));
            CHECK_EQ(violation.threshold, config.limits.finger_use_limits[std::to_underlying(Finger::RightMiddle)]);
        }

        SUBCASE("thumbs never trigger usage or movement-share vetoes") {
            ConfigDraft config = evaluation_config();
            config.metric.fingers[10] = std::to_underlying(Finger::LeftThumb);
            config.metric.fingers[24] = std::to_underlying(Finger::RightThumb);
            config.metric.finger_bases[std::to_underlying(Finger::LeftThumb)] = {0.0, 0.0};
            config.metric.finger_bases[std::to_underlying(Finger::RightThumb)] = {2.0, 1.0};
            config.limits.finger_use_limits.fill(1.0);
            config.limits.finger_use_limits[std::to_underlying(Finger::LeftThumb)] = 0.0;
            config.limits.finger_use_limits[std::to_underlying(Finger::RightThumb)] = 0.0;
            config.limits.finger_mov_limits.fill(1.0);
            config.limits.finger_mov_limits[std::to_underlying(Finger::LeftThumb)] = 0.0;
            config.limits.finger_mov_limits[std::to_underlying(Finger::RightThumb)] = 0.0;
            const auto problem = build_problem(evaluation_features(), config);
            REQUIRE(problem.has_value());
            const auto result = evaluate(*problem, evaluation_calibration(*problem), Layout::qwerty());
            REQUIRE(result.has_value());
            CHECK(result->vetoes[0].violations.empty());
            CHECK(result->vetoes[1].violations.empty());
            CHECK_EQ(result->violation_count, 0uz);
            CHECK(result->feasible);
            CHECK_EQ(result->raw_costs[0].dis_cost, doctest::Approx(1.0));
        }
    }

    TEST_CASE("hand usage imbalance is strict and reported per language") {
        SUBCASE("exactly the limit passes") {
            ConfigDraft config = evaluation_config();
            config.limits.hand_use_imbalance_limit = 0.5;
            const auto problem = build_problem(evaluation_features(), config);
            REQUIRE(problem.has_value());
            const auto result = evaluate(*problem, evaluation_calibration(*problem), Layout::qwerty());
            REQUIRE(result.has_value());
            CHECK(result->vetoes[0].violations.empty());
            CHECK(result->vetoes[1].violations.empty());
            CHECK(result->feasible);
        }

        SUBCASE("beyond the limit reports the English hand usage deviation") {
            ConfigDraft config = evaluation_config();
            config.limits.hand_use_imbalance_limit = 0.5 - 5e-10;
            const auto problem = build_problem(evaluation_features(), config);
            REQUIRE(problem.has_value());
            const auto result = evaluate(*problem, evaluation_calibration(*problem), Layout::qwerty());
            REQUIRE(result.has_value());
            const Evaluation& evaluation = *result;
            CHECK_FALSE(evaluation.feasible);
            CHECK_EQ(evaluation.violation_count, 1uz);
            CHECK_EQ(evaluation.vetoes[0].violations.size(), 0uz);
            REQUIRE_EQ(evaluation.vetoes[1].violations.size(), 1uz);
            const VetoViolation& violation = evaluation.vetoes[1].violations.front();
            CHECK_EQ(violation.rule, VetoRule::HandUsageImbalance);
            CHECK_FALSE(violation.finger.has_value());
            CHECK(violation.keys.empty());
            CHECK_EQ(violation.actual, doctest::Approx(0.5));
            CHECK_EQ(violation.threshold, config.limits.hand_use_imbalance_limit);
        }
    }

    TEST_CASE("finger movement share is strict and checked only when movement is nonzero") {
        SUBCASE("equal shares pass") {
            ConfigDraft config = evaluation_config();
            config.limits.finger_mov_limits[std::to_underlying(Finger::LeftIndex)] = 0.625;
            config.limits.finger_mov_limits[std::to_underlying(Finger::RightIndex)] = 0.375;
            config.limits.finger_mov_limits[std::to_underlying(Finger::RightMiddle)] = 1.0;
            const auto problem = build_problem(evaluation_features(), config);
            REQUIRE(problem.has_value());
            const auto result = evaluate(*problem, evaluation_calibration(*problem), Layout::qwerty());
            REQUIRE(result.has_value());
            CHECK(result->vetoes[0].violations.empty());
            CHECK(result->vetoes[1].violations.empty());
            CHECK(result->feasible);
        }

        SUBCASE("a share beyond the limit reports finger actual and threshold") {
            ConfigDraft config = evaluation_config();
            config.limits.finger_mov_limits[std::to_underlying(Finger::LeftIndex)] = 0.625 - 5e-10;
            const auto problem = build_problem(evaluation_features(), config);
            REQUIRE(problem.has_value());
            const auto result = evaluate(*problem, evaluation_calibration(*problem), Layout::qwerty());
            REQUIRE(result.has_value());
            const Evaluation& evaluation = *result;
            CHECK_FALSE(evaluation.feasible);
            CHECK_EQ(evaluation.violation_count, 1uz);
            CHECK_EQ(evaluation.vetoes[1].violations.size(), 0uz);
            REQUIRE_EQ(evaluation.vetoes[0].violations.size(), 1uz);
            const VetoViolation& violation = evaluation.vetoes[0].violations.front();
            CHECK_EQ(violation.rule, VetoRule::FingerMovementShare);
            REQUIRE(violation.finger.has_value());
            CHECK_EQ(*violation.finger, Finger::LeftIndex);
            CHECK(violation.keys.empty());
            CHECK_EQ(violation.actual, doctest::Approx(0.625));
            CHECK_EQ(violation.threshold, config.limits.finger_mov_limits[std::to_underlying(Finger::LeftIndex)]);
        }

        SUBCASE("an English movement share beyond the limit is reported in the English report") {
            ConfigDraft config = evaluation_config();
            config.limits.finger_mov_limits[std::to_underlying(Finger::RightMiddle)] = 1.0 - 5e-10;
            const auto problem = build_problem(evaluation_features(), config);
            REQUIRE(problem.has_value());
            const auto result = evaluate(*problem, evaluation_calibration(*problem), Layout::qwerty());
            REQUIRE(result.has_value());
            const Evaluation& evaluation = *result;
            CHECK_FALSE(evaluation.feasible);
            CHECK_EQ(evaluation.violation_count, 1uz);
            CHECK_EQ(evaluation.vetoes[0].violations.size(), 0uz);
            REQUIRE_EQ(evaluation.vetoes[1].violations.size(), 1uz);
            const VetoViolation& violation = evaluation.vetoes[1].violations.front();
            CHECK_EQ(violation.rule, VetoRule::FingerMovementShare);
            REQUIRE(violation.finger.has_value());
            CHECK_EQ(*violation.finger, Finger::RightMiddle);
            CHECK(violation.keys.empty());
            CHECK_EQ(violation.actual, doctest::Approx(1.0));
            CHECK_EQ(violation.threshold, config.limits.finger_mov_limits[std::to_underlying(Finger::RightMiddle)]);
        }

        SUBCASE("zero total movement skips both movement-share checks") {
            BilingualFeatures features = evaluation_features();
            features.chinese.pair_counts = make_gram_table({gram({" ", " "}, 1)});
            features.english.pair_counts = make_gram_table({gram({" ", " "}, 1)});
            ConfigDraft config = evaluation_config();
            config.limits.finger_mov_limits.fill(0.0);
            config.limits.hand_mov_imbalance_limit = 0.0;
            const auto problem = build_problem(features, config);
            REQUIRE(problem.has_value());
            const auto result = evaluate(*problem, evaluation_calibration(*problem), Layout::qwerty());
            REQUIRE(result.has_value());
            CHECK_EQ(result->raw_costs[0].dis_cost, 0.0);
            CHECK_EQ(result->raw_costs[1].dis_cost, 0.0);
            CHECK(result->vetoes[0].violations.empty());
            CHECK(result->vetoes[1].violations.empty());
            CHECK_EQ(result->violation_count, 0uz);
            CHECK(result->feasible);
        }
    }

    TEST_CASE("hand movement imbalance is strict and reported separately from usage imbalance") {
        SUBCASE("exactly the limit passes") {
            ConfigDraft config = evaluation_config();
            config.limits.hand_mov_imbalance_limit = 0.5;
            const auto problem = build_problem(evaluation_features(), config);
            REQUIRE(problem.has_value());
            const auto result = evaluate(*problem, evaluation_calibration(*problem), Layout::qwerty());
            REQUIRE(result.has_value());
            CHECK(result->vetoes[0].violations.empty());
            CHECK(result->vetoes[1].violations.empty());
            CHECK(result->feasible);
        }

        SUBCASE("beyond the limit reports the English movement deviation") {
            ConfigDraft config = evaluation_config();
            config.limits.hand_mov_imbalance_limit = 0.5 - 5e-10;
            const auto problem = build_problem(evaluation_features(), config);
            REQUIRE(problem.has_value());
            const auto result = evaluate(*problem, evaluation_calibration(*problem), Layout::qwerty());
            REQUIRE(result.has_value());
            const Evaluation& evaluation = *result;
            CHECK_FALSE(evaluation.feasible);
            CHECK_EQ(evaluation.violation_count, 1uz);
            CHECK_EQ(evaluation.vetoes[0].violations.size(), 0uz);
            REQUIRE_EQ(evaluation.vetoes[1].violations.size(), 1uz);
            const VetoViolation& violation = evaluation.vetoes[1].violations.front();
            CHECK_EQ(violation.rule, VetoRule::HandMovementImbalance);
            CHECK_FALSE(violation.finger.has_value());
            CHECK(violation.keys.empty());
            CHECK_EQ(violation.actual, doctest::Approx(0.5));
            CHECK_EQ(violation.threshold, config.limits.hand_mov_imbalance_limit);
        }
    }

    TEST_CASE("rounded usage ratios above their thresholds veto without tolerance") {
        const Layout qwerty = Layout::qwerty();

        SUBCASE("finger usage and hand usage imbalance one rounding step above their limits veto") {
            ConfigDraft config = evaluation_config();
            config.metric.fingers.fill(std::to_underlying(Finger::LeftPinky));
            const auto problem = build_problem(rounded_usage_features(), config);
            REQUIRE(problem.has_value());
            const auto usage = compute_usage_totals(*problem, qwerty, Language::Chinese);
            REQUIRE(usage.has_value());
            REQUIRE_GT(usage->finger_usage[std::to_underlying(Finger::LeftPinky)], 1.0);
            REQUIRE_GT(std::abs(usage->left_usage - 0.5), 0.5);
            REQUIRE(within_tolerance(usage->finger_usage[std::to_underlying(Finger::LeftPinky)], 1.0));
            REQUIRE(within_tolerance(std::abs(usage->left_usage - 0.5), 0.5));

            const auto result = evaluate(*problem, evaluation_calibration(*problem), qwerty);
            REQUIRE(result.has_value());
            CHECK_FALSE(result->feasible);
            CHECK_EQ(result->violation_count, 2uz);
            CHECK(result->vetoes[1].violations.empty());
            REQUIRE_EQ(result->vetoes[0].violations.size(), 2uz);
            const VetoViolation& finger_violation = result->vetoes[0].violations[0];
            CHECK_EQ(finger_violation.rule, VetoRule::FingerUsage);
            CHECK_GT(finger_violation.actual, 1.0);
            CHECK_EQ(finger_violation.threshold, 1.0);
            REQUIRE(within_tolerance(finger_violation.actual, finger_violation.threshold));
            const VetoViolation& hand_violation = result->vetoes[0].violations[1];
            CHECK_EQ(hand_violation.rule, VetoRule::HandUsageImbalance);
            CHECK_GT(hand_violation.actual, 0.5);
            CHECK_EQ(hand_violation.threshold, 0.5);
            REQUIRE(within_tolerance(hand_violation.actual, hand_violation.threshold));
        }

        SUBCASE("finger usage and hand usage imbalance clearly beyond their limits still veto") {
            BilingualFeatures features = rounded_usage_features();
            features.english.char_counts = make_char_table({{'E', 1}, {'I', 1}});
            ConfigDraft config = evaluation_config();
            config.metric.fingers.fill(std::to_underlying(Finger::LeftPinky));
            config.metric.fingers[2] = std::to_underlying(Finger::LeftRing);
            config.metric.fingers[7] = std::to_underlying(Finger::RightIndex);
            config.limits.finger_use_limits[std::to_underlying(Finger::LeftPinky)] = 0.999;
            config.limits.hand_use_imbalance_limit = 0.499;
            const auto problem = build_problem(features, config);
            REQUIRE(problem.has_value());
            const auto usage = compute_usage_totals(*problem, qwerty, Language::Chinese);
            REQUIRE(usage.has_value());
            CHECK_GT(usage->finger_usage[std::to_underlying(Finger::LeftPinky)], 1.0);
            CHECK_GT(std::abs(usage->left_usage - 0.5), 0.5);

            const auto result = evaluate(*problem, evaluation_calibration(*problem), qwerty);
            REQUIRE(result.has_value());
            CHECK_FALSE(result->feasible);
            CHECK_EQ(result->violation_count, 2uz);
            CHECK(result->vetoes[1].violations.empty());
            REQUIRE_EQ(result->vetoes[0].violations.size(), 2uz);

            const VetoViolation& finger_violation = result->vetoes[0].violations[0];
            CHECK_EQ(finger_violation.rule, VetoRule::FingerUsage);
            REQUIRE(finger_violation.finger.has_value());
            CHECK_EQ(*finger_violation.finger, Finger::LeftPinky);
            CHECK_GT(finger_violation.actual, 1.0);
            CHECK_EQ(finger_violation.threshold, 0.999);
            const VetoViolation& hand_violation = result->vetoes[0].violations[1];
            CHECK_EQ(hand_violation.rule, VetoRule::HandUsageImbalance);
            CHECK_FALSE(hand_violation.finger.has_value());
            CHECK_GT(hand_violation.actual, 0.5);
            CHECK_EQ(hand_violation.threshold, 0.499);
        }
    }

    TEST_CASE("rounded movement attribution above its threshold vetoes without tolerance") {
        const Layout qwerty = Layout::qwerty();
        const auto check_rounded_ratio = [&qwerty](const Problem& problem) {
            const auto raw = compute_raw_costs(problem, qwerty, Language::Chinese);
            const auto usage = compute_usage_totals(problem, qwerty, Language::Chinese);
            REQUIRE(raw.has_value());
            REQUIRE(usage.has_value());
            REQUIRE_GT(raw->dis_cost, 0.0);
            REQUIRE_GT(usage->left_movement, raw->dis_cost);
            const fp ratio = usage->left_movement / raw->dis_cost;
            REQUIRE_GT(ratio, 1.0);
            REQUIRE_GT(std::abs(ratio - 0.5), 0.5);
        };

        SUBCASE("hand movement deviation one rounding step above its limit vetoes") {
            ConfigDraft config = rounded_movement_config();
            config.limits.hand_mov_imbalance_limit = 0.5;
            const auto problem = build_problem(rounded_movement_features(), config);
            REQUIRE(problem.has_value());
            check_rounded_ratio(*problem);

            const auto result = evaluate(*problem, evaluation_calibration(*problem), qwerty);
            REQUIRE(result.has_value());
            CHECK_FALSE(result->feasible);
            CHECK_EQ(result->violation_count, 1uz);
            CHECK(result->vetoes[1].violations.empty());
            REQUIRE_EQ(result->vetoes[0].violations.size(), 1uz);
            const VetoViolation& violation = result->vetoes[0].violations.front();
            CHECK_EQ(violation.rule, VetoRule::HandMovementImbalance);
            CHECK_GT(violation.actual, 0.5);
            CHECK_EQ(violation.threshold, 0.5);
            REQUIRE(within_tolerance(violation.actual, violation.threshold));
        }

        SUBCASE("hand movement deviation clearly beyond the limit still vetoes") {
            ConfigDraft config = rounded_movement_config();
            config.limits.hand_mov_imbalance_limit = 0.499;
            const auto problem = build_problem(rounded_movement_features(), config);
            REQUIRE(problem.has_value());
            check_rounded_ratio(*problem);

            const auto result = evaluate(*problem, evaluation_calibration(*problem), qwerty);
            REQUIRE(result.has_value());
            CHECK_FALSE(result->feasible);
            CHECK_EQ(result->violation_count, 1uz);
            CHECK(result->vetoes[1].violations.empty());
            REQUIRE_EQ(result->vetoes[0].violations.size(), 1uz);
            const VetoViolation& violation = result->vetoes[0].violations.front();
            CHECK_EQ(violation.rule, VetoRule::HandMovementImbalance);
            CHECK_FALSE(violation.finger.has_value());
            CHECK(violation.keys.empty());
            CHECK_GT(violation.actual, 0.5);
            CHECK_EQ(violation.threshold, 0.499);
        }
    }

    TEST_CASE("ngram pain veto checks each table's canonical top-k and keeps raw sequence costs complete") {
        const Problem problem = topk_problem();
        const Calibration calibration = evaluation_calibration(problem);
        const auto result = evaluate(problem, calibration, Layout::qwerty());
        REQUIRE(result.has_value());
        const Evaluation& evaluation = *result;

        CHECK_EQ(evaluation.raw_costs[0].seq_cost, doctest::Approx(72.0 / 11.0));
        CHECK_EQ(evaluation.vetoes[1].violations.size(), 0uz);
        CHECK_FALSE(evaluation.feasible);
        CHECK_EQ(evaluation.violation_count, 3uz);
        REQUIRE_EQ(evaluation.vetoes[0].violations.size(), 3uz);

        const VetoViolation& bigram = evaluation.vetoes[0].violations[0];
        CHECK_EQ(bigram.rule, VetoRule::NgramPain);
        CHECK_EQ(bigram.keys, key_sequence({'A', 'C'}));
        CHECK_EQ(bigram.actual, doctest::Approx(4.0));
        CHECK_EQ(bigram.threshold, doctest::Approx(2.0));
        CHECK_FALSE(bigram.finger.has_value());

        const VetoViolation& trigram_one = evaluation.vetoes[0].violations[1];
        CHECK_EQ(trigram_one.rule, VetoRule::NgramPain);
        CHECK_EQ(trigram_one.keys, key_sequence({'A', 'C', 'A'}));
        CHECK_EQ(trigram_one.actual, doctest::Approx(8.0));
        CHECK_EQ(trigram_one.threshold, doctest::Approx(2.0));

        const VetoViolation& trigram_two = evaluation.vetoes[0].violations[2];
        CHECK_EQ(trigram_two.rule, VetoRule::NgramPain);
        CHECK_EQ(trigram_two.keys, key_sequence({'B', 'A', 'C'}));
        CHECK_EQ(trigram_two.actual, doctest::Approx(4.0));
        CHECK_EQ(trigram_two.threshold, doctest::Approx(2.0));

        fp contribution_sum = 0.0;
        for (const fp contribution : evaluation.contributions) {
            contribution_sum += contribution;
        }
        CHECK_EQ(evaluation.total_score, contribution_sum);
        CHECK_EQ(evaluation.contributions[2], doctest::Approx(0.2 * (72.0 / 11.0) / 8.0));
    }

    TEST_CASE("ngram pain top-one veto ignores failing entries outside the top of each table") {
        ConfigDraft config = topk_config();
        config.limits.top_k_ngrams = 1;
        const auto problem = build_problem(topk_features(), config);
        REQUIRE(problem.has_value());
        const auto result = evaluate(*problem, evaluation_calibration(*problem), Layout::qwerty());
        REQUIRE(result.has_value());
        CHECK(result->vetoes[0].violations.empty());
        CHECK(result->vetoes[1].violations.empty());
        CHECK_EQ(result->violation_count, 0uz);
        CHECK(result->feasible);
        CHECK_EQ(result->raw_costs[0].seq_cost, doctest::Approx(72.0 / 11.0));
    }

    TEST_CASE("ngram pain veto checks every available entry when fewer than top-k exist") {
        ConfigDraft config = topk_config();
        config.limits.top_k_ngrams = 10;
        const auto problem = build_problem(topk_features(), config);
        REQUIRE(problem.has_value());
        const auto result = evaluate(*problem, evaluation_calibration(*problem), Layout::qwerty());
        REQUIRE(result.has_value());
        const Evaluation& evaluation = *result;
        CHECK_FALSE(evaluation.feasible);
        CHECK_EQ(evaluation.violation_count, 5uz);
        REQUIRE_EQ(evaluation.vetoes[0].violations.size(), 5uz);
        CHECK_EQ(evaluation.vetoes[0].violations[0].keys, key_sequence({'A', 'C'}));
        CHECK_EQ(evaluation.vetoes[0].violations[1].keys, key_sequence({'C', 'A'}));
        CHECK_EQ(evaluation.vetoes[0].violations[2].keys, key_sequence({'A', 'C', 'A'}));
        CHECK_EQ(evaluation.vetoes[0].violations[3].keys, key_sequence({'B', 'A', 'C'}));
        CHECK_EQ(evaluation.vetoes[0].violations[4].keys, key_sequence({'A', 'C', 'B'}));
        CHECK_EQ(evaluation.vetoes[0].violations[1].actual, doctest::Approx(8.0));
        CHECK_EQ(evaluation.vetoes[0].violations[4].actual, doctest::Approx(4.0));
        CHECK_EQ(evaluation.raw_costs[0].seq_cost, doctest::Approx(72.0 / 11.0));
    }

    TEST_CASE("ngram pain veto compares against the cost mapped from the allowed pain level") {
        ConfigDraft config = topk_config();
        config.metric.pain_costs = {0.0, 3.0, 8.0, 100.0, 1000.0};
        config.limits.allowed_pain_level = 2;
        config.limits.top_k_ngrams = 10;
        const auto problem = build_problem(topk_features(), config);
        REQUIRE(problem.has_value());
        const auto result = evaluate(*problem, evaluation_calibration(*problem), Layout::qwerty());
        REQUIRE(result.has_value());
        const Evaluation& evaluation = *result;

        CHECK_FALSE(evaluation.feasible);
        CHECK_EQ(evaluation.violation_count, 5uz);
        REQUIRE_EQ(evaluation.vetoes[0].violations.size(), 5uz);
        const std::array<std::vector<KeyVal>, 5> expected_keys{{
            key_sequence({'A', 'C'}),
            key_sequence({'C', 'A'}),
            key_sequence({'A', 'C', 'A'}),
            key_sequence({'B', 'A', 'C'}),
            key_sequence({'A', 'C', 'B'}),
        }};
        const std::array<fp, 5> expected_actuals{100.0, 1000.0, 1000.0, 100.0, 100.0};
        for (uz index = 0; index < expected_keys.size(); ++index) {
            CHECK_EQ(evaluation.vetoes[0].violations[index].keys, expected_keys[index]);
            CHECK_EQ(evaluation.vetoes[0].violations[index].actual, doctest::Approx(expected_actuals[index]));
            CHECK_EQ(evaluation.vetoes[0].violations[index].threshold, doctest::Approx(8.0));
        }
        CHECK_EQ(evaluation.raw_costs[0].seq_cost, doctest::Approx(1244.0 / 11.0 + 279.0));
    }

    TEST_CASE("ngram pain veto rejects an excess inside numeric tolerance") {
        ConfigDraft config = topk_config();
        config.limits.allowed_pain_level = 2;
        config.metric.pain_costs = {0.0, 1.0, 4.0, 4.0 + 5e-10, 8.0};
        const auto problem = build_problem(topk_features(), config);
        REQUIRE(problem.has_value());
        const auto result = evaluate(*problem, evaluation_calibration(*problem), Layout::qwerty());
        REQUIRE(result.has_value());
        const Evaluation& evaluation = *result;

        CHECK_FALSE(evaluation.feasible);
        CHECK_EQ(evaluation.violation_count, 3uz);
        REQUIRE_EQ(evaluation.vetoes[0].violations.size(), 3uz);
        const VetoViolation& bigram = evaluation.vetoes[0].violations[0];
        CHECK_EQ(bigram.rule, VetoRule::NgramPain);
        CHECK_EQ(bigram.keys, key_sequence({'A', 'C'}));
        CHECK_EQ(bigram.actual, 4.0 + 5e-10);
        CHECK_EQ(bigram.threshold, 4.0);
        REQUIRE(within_tolerance(bigram.actual, bigram.threshold));
        CHECK_EQ(evaluation.vetoes[0].violations[1].keys, key_sequence({'A', 'C', 'A'}));
        CHECK_EQ(evaluation.vetoes[0].violations[2].keys, key_sequence({'B', 'A', 'C'}));
    }

    TEST_CASE("ngram pain top-k and veto reports do not depend on input entry order") {
        BilingualFeatures ordered_features = topk_features();
        const auto ordered_problem = build_problem(ordered_features, topk_config());
        REQUIRE(ordered_problem.has_value());
        const Calibration calibration = evaluation_calibration(*ordered_problem);
        const auto ordered_evaluation = evaluate(*ordered_problem, calibration, Layout::qwerty());
        REQUIRE(ordered_evaluation.has_value());

        BilingualFeatures reversed_features = topk_features();
        ProfileDraft& chinese = reversed_features.chinese;
        std::reverse(chinese.char_counts.entries.begin(), chinese.char_counts.entries.end());
        std::reverse(chinese.pair_counts.entries.begin(), chinese.pair_counts.entries.end());
        std::reverse(chinese.bigram_counts.entries.begin(), chinese.bigram_counts.entries.end());
        std::reverse(chinese.trigram_counts.entries.begin(), chinese.trigram_counts.entries.end());
        ProfileDraft& english = reversed_features.english;
        std::reverse(english.bigram_counts.entries.begin(), english.bigram_counts.entries.end());
        const auto reversed_problem = build_problem(reversed_features, topk_config());
        REQUIRE(reversed_problem.has_value());
        CHECK_EQ(reversed_problem->calibration_domain_id(), ordered_problem->calibration_domain_id());
        const auto reversed_evaluation = evaluate(*reversed_problem, calibration, Layout::qwerty());
        REQUIRE(reversed_evaluation.has_value());
        CHECK_EQ(*ordered_evaluation, *reversed_evaluation);
    }

    TEST_CASE("usage totals attribute finger and hand usage and movement independently per language") {
        const Problem problem = evaluation_problem();
        const auto chinese_result = compute_usage_totals(problem, Layout::qwerty(), Language::Chinese);
        REQUIRE(chinese_result.has_value());
        const UsageTotals& chinese = *chinese_result;
        CHECK_EQ(chinese.finger_usage[std::to_underlying(Finger::LeftIndex)], doctest::Approx(0.75));
        CHECK_EQ(chinese.finger_usage[std::to_underlying(Finger::RightIndex)], doctest::Approx(0.25));
        CHECK_EQ(chinese.finger_movement[std::to_underlying(Finger::LeftIndex)], doctest::Approx(0.625));
        CHECK_EQ(chinese.finger_movement[std::to_underlying(Finger::RightIndex)], doctest::Approx(0.375));
        CHECK_EQ(chinese.left_usage, doctest::Approx(0.75));
        CHECK_EQ(chinese.right_usage, doctest::Approx(0.25));
        CHECK_EQ(chinese.left_movement, doctest::Approx(0.625));
        CHECK_EQ(chinese.right_movement, doctest::Approx(0.375));
        for (uz finger = 0; finger < FINGER_COUNT; ++finger) {
            if (finger != std::to_underlying(Finger::LeftIndex) && finger != std::to_underlying(Finger::RightIndex)) {
                CHECK_EQ(chinese.finger_usage[finger], 0.0);
                CHECK_EQ(chinese.finger_movement[finger], 0.0);
            }
        }

        const auto english_result = compute_usage_totals(problem, Layout::qwerty(), Language::English);
        REQUIRE(english_result.has_value());
        const UsageTotals& english = *english_result;
        CHECK_EQ(english.finger_usage[std::to_underlying(Finger::RightMiddle)], doctest::Approx(1.0));
        CHECK_EQ(english.finger_movement[std::to_underlying(Finger::RightMiddle)], doctest::Approx(1.0));
        CHECK_EQ(english.left_usage, 0.0);
        CHECK_EQ(english.right_usage, doctest::Approx(1.0));
        CHECK_EQ(english.left_movement, 0.0);
        CHECK_EQ(english.right_movement, doctest::Approx(1.0));
        for (uz finger = 0; finger < FINGER_COUNT; ++finger) {
            if (finger != std::to_underlying(Finger::RightMiddle)) {
                CHECK_EQ(english.finger_usage[finger], 0.0);
                CHECK_EQ(english.finger_movement[finger], 0.0);
            }
        }

        const auto rejected = compute_usage_totals(problem, rejected_layout(), Language::Chinese);
        REQUIRE_FALSE(rejected.has_value());
        CHECK_EQ(rejected.error().category, CoreErrorCategory::InvalidLayout);
        CHECK_EQ(rejected.error().code, CoreErrorCode::LayoutNotAccepted);
    }

}
