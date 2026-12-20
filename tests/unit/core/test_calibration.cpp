#include <doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include "_test_fixture_helpers.hpp"
#include "core/calibration.hpp"
#include "core/config.hpp"
#include "core/layout.hpp"
#include "core/metric.hpp"
#include "core/problem.hpp"

namespace {

using namespace clubmoss;
using namespace clubmoss::testing;

auto key_string(const KeyVal value) -> std::string {
    return std::string(1, value.raw());
}

auto make_two_layout_config() -> ConfigDraft {
    ConfigDraft config = valid_config_draft();
    config.layout.fixed_keys.clear();
    config.layout.zones.clear();
    for (uz pos = 0; pos < KEY_COUNT; ++pos) {
        if (pos == 10 or pos == 2) {
            continue;
        }
        config.layout.fixed_keys.push_back(FixedKeyDraft{
            .pos = static_cast<std::int64_t>(pos),
            .val = key_string(Layout::qwerty().val_at(KeyPos::from_index(pos))),
        });
    }
    config.layout.zones = {
        ZoneDraft{
            .positions = {10, 2},
            .values = {"A", "E"},
        },
    };
    config.metric.pain_levels = {};
    config.metric.pain_levels[15][10] = 2;
    config.metric.pain_levels[15][2] = 3;
    config.metric.pain_levels[10][8] = 1;
    config.metric.pain_levels[2][8] = 4;
    config.metric.pain_levels[2][18] = 3;
    return config;
}

auto make_two_zone_config() -> ConfigDraft {
    ConfigDraft config = valid_config_draft();
    config.layout.fixed_keys.clear();
    config.layout.zones.clear();
    const std::array<uz, 5> mutable_positions{0, 1, 2, 10, 11};
    for (uz pos = 0; pos < KEY_COUNT; ++pos) {
        if (std::ranges::find(mutable_positions, pos) != mutable_positions.end()) {
            continue;
        }
        config.layout.fixed_keys.push_back(FixedKeyDraft{
            .pos = static_cast<std::int64_t>(pos),
            .val = key_string(Layout::qwerty().val_at(KeyPos::from_index(pos))),
        });
    }
    config.layout.zones = {
        ZoneDraft{
            .positions = {0, 1, 2},
            .values = {"Q", "W", "E"},
        },
        ZoneDraft{
            .positions = {10, 11},
            .values = {"A", "S"},
        },
    };
    return config;
}

auto make_all_fixed_config() -> ConfigDraft {
    ConfigDraft config = valid_config_draft();
    config.layout.fixed_keys.clear();
    config.layout.zones.clear();
    for (uz pos = 0; pos < KEY_COUNT; ++pos) {
        config.layout.fixed_keys.push_back(FixedKeyDraft{
            .pos = static_cast<std::int64_t>(pos),
            .val = key_string(Layout::qwerty().val_at(KeyPos::from_index(pos))),
        });
    }
    return config;
}

auto make_large_single_zone_config() -> ConfigDraft {
    ConfigDraft config = valid_config_draft();
    config.layout.fixed_keys.clear();
    config.layout.zones.clear();
    ZoneDraft zone;
    const Layout qwerty = Layout::qwerty();
    for (uz pos = 0; pos < KEY_COUNT; ++pos) {
        zone.positions.push_back(static_cast<std::int64_t>(pos));
        zone.values.push_back(key_string(qwerty.val_at(KeyPos::from_index(pos))));
    }
    config.layout.zones.push_back(std::move(zone));
    config.metric.pain_levels = {};
    config.metric.pain_levels[28][29] = 4;
    return config;
}

auto make_rearrangement_features() -> BilingualFeatures {
    BilingualFeatures features = valid_features();
    features.chinese.char_counts = CharTableDraft{
        .total_occurrences = 15,
        .retained_occurrences = 15,
        .entries = char_counts({{'Q', 5}, {'W', 3}, {'E', 1}, {'A', 4}, {'S', 2}}),
    };
    features.chinese.pair_counts = GramTableDraft{
        .total_occurrences = 1,
        .retained_occurrences = 1,
        .entries = {gram({"N", "I"}, 1)},
    };
    features.chinese.bigram_counts = GramTableDraft{
        .total_occurrences = 1,
        .retained_occurrences = 1,
        .entries = {gram({"N", "I"}, 1)},
    };
    features.chinese.trigram_counts = GramTableDraft{
        .total_occurrences = 1,
        .retained_occurrences = 1,
        .entries = {gram({"N", "I", "H"}, 1)},
    };
    return features;
}

auto enumerate_layouts(const LayoutPlan& plan) -> std::vector<Layout> {
    std::array<KeyVal, KEY_COUNT> values{};
    for (const Key& key : plan.fixed_keys()) {
        values[key.pos.index()] = key.val;
    }
    std::vector<Layout> layouts;
    const auto visit = [&](auto&& self, const uz zone_index, std::array<KeyVal, KEY_COUNT>& current) -> void {
        if (zone_index == plan.zones().size()) {
            const auto layout = Layout::from_values(current);
            REQUIRE(layout.has_value());
            layouts.push_back(*layout);
            return;
        }
        const Zone& zone = plan.zones()[zone_index];
        std::vector<KeyVal> values_in_zone = zone.values;
        std::ranges::sort(values_in_zone);
        do {
            for (uz i = 0; i < zone.positions.size(); ++i) {
                current[zone.positions[i].index()] = values_in_zone[i];
            }
            self(self, zone_index + 1, current);
        } while (std::next_permutation(values_in_zone.begin(), values_in_zone.end()));
    };
    visit(visit, 0uz, values);
    return layouts;
}

auto checked_extrema(
    const Problem& problem,
    const Language language,
    const MetricId metric
) -> std::pair<fp, fp> {
    fp minimum = std::numeric_limits<fp>::infinity();
    fp maximum = -std::numeric_limits<fp>::infinity();
    const auto layouts = enumerate_layouts(problem.config().layout());
    REQUIRE(not layouts.empty());
    for (const Layout& layout : layouts) {
        const auto costs = compute_raw_costs(problem, layout, language);
        REQUIRE(costs.has_value());
        const fp value = costs->at(metric);
        minimum = std::min(minimum, value);
        maximum = std::max(maximum, value);
    }
    return {minimum, maximum};
}

auto slot_index(const Language language, const MetricId metric) -> uz {
    return MetricSlot{.language = language, .metric = metric}.index();
}

} // anonymous namespace

TEST_SUITE("calibration") {

    TEST_CASE("a two-layout problem calibrates six ordered finite slots with exact analytic key extrema") {
        const auto problem = build_problem(valid_features(), make_two_layout_config());
        REQUIRE(problem.has_value());
        const auto calibration_result = calibrate(*problem);
        REQUIRE(calibration_result.has_value());
        const Calibration& calibration = *calibration_result;

        CHECK_EQ(calibration.domain_id, problem->calibration_domain_id());
        for (uz index = 0; index < METRIC_SLOT_COUNT; ++index) {
            const auto expected_slot = MetricSlot::from_index(index);
            REQUIRE(expected_slot.has_value());
            CHECK_EQ(calibration.slots[index].slot, *expected_slot);
            CHECK_EQ(calibration.at(*expected_slot).slot, *expected_slot);
            CHECK(std::isfinite(calibration.slots[index].range.min));
            CHECK(std::isfinite(calibration.slots[index].range.max));
            CHECK_LE(calibration.slots[index].range.min, calibration.slots[index].range.max);
            const MetricRange& range = calibration.slots[index].range;
            if (expected_slot->metric == MetricId::KeyCost) {
                CHECK_EQ(range.basis, range.min == range.max ? RangeBasis::Constant : RangeBasis::Analytic);
            } else {
                CHECK_EQ(range.basis, range.min == range.max ? RangeBasis::Constant : RangeBasis::Searched);
            }
        }

        const CalibrationSlot& chinese_key = calibration.at({Language::Chinese, MetricId::KeyCost});
        CHECK_EQ(chinese_key.range.basis, RangeBasis::Analytic);
        CHECK_EQ(chinese_key.range.min, doctest::Approx(4.0));
        CHECK_EQ(chinese_key.range.max, doctest::Approx(4.4));
        CHECK_EQ(chinese_key.evaluations_used, 0uz);

        const CalibrationSlot& english_key = calibration.at({Language::English, MetricId::KeyCost});
        CHECK_EQ(english_key.range.basis, RangeBasis::Analytic);
        CHECK_EQ(english_key.range.min, doctest::Approx(2.2));
        CHECK_EQ(english_key.range.max, doctest::Approx(2.6));
        CHECK_EQ(english_key.evaluations_used, 0uz);

        uz total_evaluations = 0;
        for (const Language language : {Language::Chinese, Language::English}) {
            for (const MetricId metric : {MetricId::DisCost, MetricId::SeqCost}) {
                const auto [minimum, maximum] = checked_extrema(*problem, language, metric);
                CHECK_GT(maximum, minimum);
                const CalibrationSlot& slot = calibration.at({language, metric});
                CHECK_EQ(slot.range.basis, RangeBasis::Searched);
                CHECK_EQ(slot.range.min, doctest::Approx(minimum));
                CHECK_EQ(slot.range.max, doctest::Approx(maximum));
                CHECK_EQ(slot.evaluations_used, 2uz);
                total_evaluations += slot.evaluations_used;
            }
        }
        for (const CalibrationSlot& slot : calibration.slots) {
            if (slot.slot.metric == MetricId::KeyCost) {
                total_evaluations += slot.evaluations_used;
            }
        }
        CHECK_EQ(calibration.evaluations_used, total_evaluations);
        CHECK_EQ(calibration.evaluations_used, 8uz);
    }

    TEST_CASE("key extrema follow the rearrangement inequality across multiple mutable zones") {
        const auto problem = build_problem(make_rearrangement_features(), make_two_zone_config());
        REQUIRE(problem.has_value());
        const auto calibration_result = calibrate(*problem);
        REQUIRE(calibration_result.has_value());
        const Calibration& calibration = *calibration_result;

        const CalibrationSlot& chinese_key = calibration.at({Language::Chinese, MetricId::KeyCost});
        CHECK_EQ(chinese_key.range.basis, RangeBasis::Analytic);
        CHECK_EQ(chinese_key.range.min, doctest::Approx(41.0 / 15.0));
        CHECK_EQ(chinese_key.range.max, doctest::Approx(67.0 / 15.0));
        CHECK_EQ(chinese_key.evaluations_used, 0uz);

        const CalibrationSlot& english_key = calibration.at({Language::English, MetricId::KeyCost});
        CHECK_EQ(english_key.range.basis, RangeBasis::Analytic);
        CHECK_EQ(english_key.range.min, doctest::Approx(2.6));
        CHECK_EQ(english_key.range.max, doctest::Approx(3.8));
        CHECK_EQ(english_key.evaluations_used, 0uz);

        const auto layouts = enumerate_layouts(problem->config().layout());
        REQUIRE_EQ(layouts.size(), 12uz);
        uz total_evaluations = 0;
        for (const Language language : {Language::Chinese, Language::English}) {
            for (const MetricId metric : {MetricId::KeyCost, MetricId::DisCost, MetricId::SeqCost}) {
                const auto [minimum, maximum] = checked_extrema(*problem, language, metric);
                const CalibrationSlot& slot = calibration.at({language, metric});
                CHECK_EQ(slot.range.min, doctest::Approx(minimum));
                CHECK_EQ(slot.range.max, doctest::Approx(maximum));
                if (metric == MetricId::KeyCost) {
                    CHECK_EQ(slot.evaluations_used, 0uz);
                    CHECK_EQ(slot.range.basis, slot.range.min == slot.range.max
                                                   ? RangeBasis::Constant
                                                   : RangeBasis::Analytic);
                } else {
                    CHECK_EQ(slot.evaluations_used, 12uz);
                    CHECK_EQ(slot.range.basis, slot.range.min == slot.range.max
                                                   ? RangeBasis::Constant
                                                   : RangeBasis::Searched);
                }
                total_evaluations += slot.evaluations_used;
            }
        }
        CHECK_EQ(calibration.evaluations_used, total_evaluations);
        CHECK_EQ(calibration.evaluations_used, 48uz);
    }

    TEST_CASE("a fully fixed layout yields constant ranges for all six slots") {
        const auto problem = build_problem(valid_features(), make_all_fixed_config());
        REQUIRE(problem.has_value());
        const auto calibration_result = calibrate(*problem);
        REQUIRE(calibration_result.has_value());
        const Calibration& calibration = *calibration_result;
        CHECK_EQ(calibration.domain_id, problem->calibration_domain_id());

        const Layout qwerty = Layout::qwerty();
        uz total_evaluations = 0;
        for (const Language language : {Language::Chinese, Language::English}) {
            const auto costs = compute_raw_costs(*problem, qwerty, language);
            REQUIRE(costs.has_value());
            for (const MetricId metric : {MetricId::KeyCost, MetricId::DisCost, MetricId::SeqCost}) {
                const CalibrationSlot& slot = calibration.at({language, metric});
                CHECK_EQ(slot.range.basis, RangeBasis::Constant);
                CHECK_EQ(slot.range.min, doctest::Approx(costs->at(metric)));
                CHECK_EQ(slot.range.max, doctest::Approx(costs->at(metric)));
                CHECK_EQ(slot.range.min, slot.range.max);
                if (metric == MetricId::KeyCost) {
                    CHECK_EQ(slot.evaluations_used, 0uz);
                } else {
                    CHECK_EQ(slot.evaluations_used, 1uz);
                }
                total_evaluations += slot.evaluations_used;
            }
        }
        CHECK_EQ(calibration.evaluations_used, total_evaluations);
        CHECK_EQ(calibration.evaluations_used, 4uz);
    }

    TEST_CASE("searched slots use the calibration budget and repeat identically") {
        const auto problem = build_problem(valid_features(), valid_config_draft());
        REQUIRE(problem.has_value());
        const auto first = calibrate(*problem);
        REQUIRE(first.has_value());
        const auto second = calibrate(*problem);
        REQUIRE(second.has_value());
        CHECK_EQ(first->domain_id, problem->calibration_domain_id());
        CHECK_EQ(*first, *second);
        CHECK_EQ(first->evaluations_used, second->evaluations_used);

        uz total_evaluations = 0;
        for (uz index = 0; index < METRIC_SLOT_COUNT; ++index) {
            const CalibrationSlot& slot = first->slots[index];
            const auto expected_slot = MetricSlot::from_index(index);
            REQUIRE(expected_slot.has_value());
            CHECK_EQ(slot.slot, *expected_slot);
            CHECK(std::isfinite(slot.range.min));
            CHECK(std::isfinite(slot.range.max));
            CHECK_LE(slot.range.min, slot.range.max);
            if (slot.slot.metric == MetricId::KeyCost) {
                CHECK_EQ(slot.evaluations_used, 0uz);
                CHECK_EQ(slot.range.basis, RangeBasis::Analytic);
                CHECK_GT(slot.range.max, slot.range.min);
            } else {
                CHECK_EQ(slot.evaluations_used, CALIBRATION_EVALUATION_BUDGET);
                CHECK_EQ(slot.range.basis, RangeBasis::Searched);
            }
            total_evaluations += slot.evaluations_used;
        }
        CHECK_EQ(first->evaluations_used, total_evaluations);
        CHECK_EQ(first->evaluations_used, 4uz * CALIBRATION_EVALUATION_BUDGET);
        for (const Language language : {Language::Chinese, Language::English}) {
            const CalibrationSlot& seq = first->at({language, MetricId::SeqCost});
            CHECK_EQ(seq.range.basis, RangeBasis::Searched);
            CHECK_EQ(seq.range.min, doctest::Approx(0.0));
            CHECK_EQ(seq.range.max, doctest::Approx(0.0));
        }
    }

    TEST_CASE("a sampled point range on a large layout space is not reported as proven constant") {
        const auto problem = build_problem(valid_features(), make_large_single_zone_config());
        REQUIRE(problem.has_value());
        const auto calibration_result = calibrate(*problem);
        REQUIRE(calibration_result.has_value());
        const Calibration& calibration = *calibration_result;

        const CalibrationSlot& chinese_seq = calibration.at({Language::Chinese, MetricId::SeqCost});
        CHECK_EQ(chinese_seq.evaluations_used, CALIBRATION_EVALUATION_BUDGET);
        CHECK_EQ(chinese_seq.range.basis, RangeBasis::Searched);
        CHECK_EQ(chinese_seq.range.min, doctest::Approx(0.0));
        CHECK_EQ(chinese_seq.range.max, doctest::Approx(0.0));

        const Layout qwerty = Layout::qwerty();
        std::array<KeyVal, KEY_COUNT> values = qwerty.values();
        const KeyPos n_pos = qwerty.pos_of(KeyVal::from_raw('N'));
        const KeyPos i_pos = qwerty.pos_of(KeyVal::from_raw('I'));
        std::swap(values[n_pos.index()], values[28]);
        std::swap(values[i_pos.index()], values[29]);
        const auto witness = Layout::from_values(values);
        REQUIRE(witness.has_value());
        REQUIRE(problem->config().layout().accepts(*witness));

        const auto costs = compute_raw_costs(*problem, *witness, Language::Chinese);
        REQUIRE(costs.has_value());
        CHECK_EQ(costs->seq_cost, doctest::Approx(8.0 / 3.0));
        CHECK_GT(costs->seq_cost, chinese_seq.range.max);
    }

    TEST_CASE("calibration identity ignores scoring controls but follows domain inputs") {
        const auto base_problem = build_problem(valid_features(), valid_config_draft());
        REQUIRE(base_problem.has_value());
        const auto base_calibration = calibrate(*base_problem);
        REQUIRE(base_calibration.has_value());
        CHECK_EQ(base_calibration->domain_id, base_problem->calibration_domain_id());

        ConfigDraft changed = valid_config_draft();
        changed.weights.weights = {{{0.0, 2.0, 3.0}, {4.0, 0.5, 0.0}}};
        changed.limits.finger_use_limits[0] = 0.4;
        changed.limits.finger_mov_limits[9] = 0.9;
        changed.limits.hand_use_imbalance_limit = 0.3;
        changed.limits.hand_mov_imbalance_limit = 0.4;
        changed.limits.allowed_pain_level = 4;
        changed.limits.top_k_ngrams = 1;
        changed.engine = EngineConfigDraft{
            .population_size = 777,
            .max_epochs = 99,
            .epoch_stagnation_limit = 4,
            .max_restarts = 7,
        };
        const auto changed_problem = build_problem(valid_features(), changed);
        REQUIRE(changed_problem.has_value());
        CHECK_EQ(changed_problem->calibration_domain_id(), base_problem->calibration_domain_id());
        const auto changed_calibration = calibrate(*changed_problem);
        REQUIRE(changed_calibration.has_value());
        CHECK_EQ(*changed_calibration, *base_calibration);

        SUBCASE("a changed language profile binds a new calibration identity") {
            BilingualFeatures features = valid_features();
            auto& entries = features.english.char_counts.entries;
            const auto entry = std::ranges::find_if(entries, [](const CharCountDraft& item) {
                return item.key == "E";
            });
            REQUIRE(entry != entries.end());
            entry->count = 2;
            features.english.char_counts.total_occurrences = 6;
            features.english.char_counts.retained_occurrences = 6;
            const auto other = build_problem(features, valid_config_draft());
            REQUIRE(other.has_value());
            CHECK_NE(other->calibration_domain_id(), base_problem->calibration_domain_id());
            const auto other_calibration = calibrate(*other);
            REQUIRE(other_calibration.has_value());
            CHECK_EQ(other_calibration->domain_id, other->calibration_domain_id());
            CHECK_NE(*other_calibration, *base_calibration);
        }

        SUBCASE("changed metric parameters bind a new calibration identity") {
            ConfigDraft metric_changed = valid_config_draft();
            metric_changed.metric.key_costs[0] += 0.5;
            const auto other = build_problem(valid_features(), metric_changed);
            REQUIRE(other.has_value());
            CHECK_NE(other->calibration_domain_id(), base_problem->calibration_domain_id());
            const auto other_calibration = calibrate(*other);
            REQUIRE(other_calibration.has_value());
            CHECK_EQ(other_calibration->domain_id, other->calibration_domain_id());
            CHECK_NE(*other_calibration, *base_calibration);
        }

        SUBCASE("changed layout constraints bind a new calibration identity") {
            const auto other = build_problem(valid_features(), make_two_layout_config());
            REQUIRE(other.has_value());
            CHECK_NE(other->calibration_domain_id(), base_problem->calibration_domain_id());
            const auto other_calibration = calibrate(*other);
            REQUIRE(other_calibration.has_value());
            CHECK_EQ(other_calibration->domain_id, other->calibration_domain_id());
            CHECK_NE(*other_calibration, *base_calibration);
        }
    }

    TEST_CASE("calibration refuses to freeze a non-finite searched range") {
        ConfigDraft config = valid_config_draft();
        for (uz pos = 0; pos < KEY_COUNT; ++pos) {
            config.metric.coordinates[pos] = {
                pos % 2 == 0 ? 1e308 : -1e308,
                1e308,
            };
        }
        const auto problem = build_problem(valid_features(), config);
        REQUIRE(problem.has_value());
        const auto result = calibrate(*problem);
        REQUIRE_FALSE(result.has_value());
        CHECK_EQ(result.error().category, CoreErrorCategory::InternalError);
        CHECK_EQ(result.error().code, CoreErrorCode::NotFinite);
        REQUIRE(result.error().context.slot.has_value());
        CHECK_EQ(result.error().context.slot->language, Language::Chinese);
        CHECK_EQ(result.error().context.slot->metric, MetricId::DisCost);
    }

}
