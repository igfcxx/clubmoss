#include <doctest.h>

#include <cmath>
#include <cstdint>
#include <limits>

#include "core/config.hpp"
#include "core/errors.hpp"
#include "core/layout.hpp"

#include "_test_fixture_helpers.hpp"

namespace {

using namespace clubmoss;
using namespace clubmoss::testing;

const fp NAN_VALUE = std::numeric_limits<fp>::quiet_NaN();
const fp INF_VALUE = std::numeric_limits<fp>::infinity();

} // anonymous namespace

TEST_SUITE("config") {

    TEST_CASE("a complete valid configuration keeps every supplied value") {
        ConfigDraft draft = valid_config_draft();
        draft.weights.weights = {{{0.0, 2.5, 1.0}, {0.5, 0.0, 3.0}}};
        draft.metric.pain_levels[0][3] = 4;

        const auto result = build_config(draft);
        REQUIRE(result.has_value());
        const Config& config = *result;
        CHECK(config.layout().accepts(Layout::qwerty()));
        CHECK_EQ(config.layout().fixed_keys().size(), 4uz);
        CHECK_EQ(config.layout().zones().size(), 2uz);

        CHECK_EQ(config.metric().key_costs()[0], doctest::Approx(9.0));
        CHECK_EQ(config.metric().key_costs()[11], doctest::Approx(0.0));
        CHECK_EQ(config.metric().coordinates()[10].x, doctest::Approx(0.25));
        CHECK_EQ(config.metric().coordinates()[29].y, doctest::Approx(2.0));
        CHECK_EQ(config.metric().fingers()[4], Finger::LeftIndex);
        CHECK_EQ(config.metric().fingers()[5], Finger::RightIndex);
        CHECK_EQ(config.metric().fingers()[25], Finger::RightIndex);
        CHECK_EQ(config.metric().finger_bases()[9].x, doctest::Approx(9.0));
        CHECK_EQ(config.metric().pain_levels()[0][3], PainLevel::Extreme);
        CHECK_EQ(config.metric().pain_levels()[3][0], PainLevel::No);
        CHECK_EQ(config.metric().pain_costs()[4], doctest::Approx(8.0));
        CHECK_EQ(config.metric().pain_costs()[0], doctest::Approx(0.0));

        CHECK_EQ(config.limits().finger_use_limits()[4], doctest::Approx(100.0));
        CHECK_EQ(config.limits().finger_mov_limits()[0], doctest::Approx(0.12));
        CHECK_EQ(config.limits().hand_use_imbalance_limit(), doctest::Approx(0.025));
        CHECK_EQ(config.limits().hand_mov_imbalance_limit(), doctest::Approx(0.05));
        CHECK_EQ(config.limits().allowed_pain_level(), PainLevel::Severe);
        CHECK_EQ(config.limits().top_k_ngrams(), 10uz);

        CHECK_EQ(config.weights().at(Language::Chinese, MetricId::KeyCost), doctest::Approx(0.0));
        CHECK_EQ(config.weights().at(Language::Chinese, MetricId::DisCost), doctest::Approx(2.5));
        CHECK_EQ(config.weights().at(Language::English, MetricId::SeqCost), doctest::Approx(3.0));

        CHECK_EQ(config.engine().population_size(), 16uz);
        CHECK_EQ(config.engine().max_epochs(), 5uz);
        CHECK_EQ(config.engine().epoch_stagnation_limit(), 2uz);
        CHECK_EQ(config.engine().max_restarts(), 0uz);
    }

    TEST_CASE("zero weights are legal and are not normalized per language") {
        ConfigDraft draft = valid_config_draft();
        draft.weights.weights = {{{0.0, 0.0, 0.0}, {2.0, 0.0, 7.5}}};
        const auto result = build_config(draft);
        REQUIRE(result.has_value());
        CHECK_EQ(result->weights().at(Language::Chinese, MetricId::KeyCost), doctest::Approx(0.0));
        CHECK_EQ(result->weights().at(Language::English, MetricId::KeyCost), doctest::Approx(2.0));
        CHECK_EQ(result->weights().at(Language::English, MetricId::SeqCost), doctest::Approx(7.5));

        ConfigDraft zero = valid_config_draft();
        zero.weights.weights = {};
        CHECK(build_config(zero).has_value());

        ConfigDraft unpadded = valid_config_draft();
        unpadded.limits.finger_use_limits[4] = 0.0;
        unpadded.limits.finger_mov_limits[5] = 0.0;
        unpadded.limits.hand_use_imbalance_limit = 0.0;
        unpadded.limits.hand_mov_imbalance_limit = 0.0;
        unpadded.limits.allowed_pain_level = 0;
        unpadded.limits.top_k_ngrams = 1;
        const auto unpadded_result = build_config(unpadded);
        REQUIRE(unpadded_result.has_value());
        CHECK_EQ(unpadded_result->limits().allowed_pain_level(), PainLevel::No);
        CHECK_EQ(unpadded_result->limits().top_k_ngrams(), 1uz);

        ConfigDraft maximum_pain = valid_config_draft();
        maximum_pain.limits.allowed_pain_level = 4;
        const auto maximum_pain_result = build_config(maximum_pain);
        REQUIRE(maximum_pain_result.has_value());
        CHECK_EQ(maximum_pain_result->limits().allowed_pain_level(), PainLevel::Extreme);
    }

    TEST_CASE("layout validation failures propagate with the configuration category") {
        ConfigDraft draft = valid_config_draft();
        draft.layout.zones[0].positions.clear();
        const auto result = build_config(draft);
        REQUIRE_FALSE(result.has_value());
        CHECK_EQ(result.error().category, CoreErrorCategory::InvalidConfig);
        CHECK_EQ(result.error().code, CoreErrorCode::EmptyZone);
        CHECK_EQ(result.error().context.field_path, "layout.mutable_zones[0].positions");
        CHECK_EQ(result.error().context.zone_index, 0uz);
    }

    TEST_CASE("invalid metric values are located by field path") {
        SUBCASE("negative and non-finite costs and coordinates") {
            ConfigDraft negative_cost = valid_config_draft();
            negative_cost.metric.key_costs[3] = -0.25;
            const auto negative_cost_result = build_config(negative_cost);
            REQUIRE_FALSE(negative_cost_result.has_value());
            CHECK_EQ(negative_cost_result.error().category, CoreErrorCategory::InvalidConfig);
            CHECK_EQ(negative_cost_result.error().code, CoreErrorCode::OutOfRange);
            CHECK_EQ(negative_cost_result.error().context.field_path, "metric.key_costs[3]");

            ConfigDraft nan_cost = valid_config_draft();
            nan_cost.metric.key_costs[7] = NAN_VALUE;
            const auto nan_cost_result = build_config(nan_cost);
            REQUIRE_FALSE(nan_cost_result.has_value());
            CHECK_EQ(nan_cost_result.error().code, CoreErrorCode::NotFinite);
            CHECK_EQ(nan_cost_result.error().context.field_path, "metric.key_costs[7]");

            ConfigDraft infinite_coordinate = valid_config_draft();
            infinite_coordinate.metric.coordinates[12][1] = INF_VALUE;
            const auto infinite_coordinate_result = build_config(infinite_coordinate);
            REQUIRE_FALSE(infinite_coordinate_result.has_value());
            CHECK_EQ(infinite_coordinate_result.error().code, CoreErrorCode::NotFinite);
            CHECK_EQ(infinite_coordinate_result.error().context.field_path, "metric.coordinates[12].y");

            // Coordinates may be negative or non-integral.
            ConfigDraft signed_coordinate = valid_config_draft();
            signed_coordinate.metric.coordinates[0] = {-3.5, -2.25};
            signed_coordinate.metric.finger_bases[0] = {-1.0, 0.5};
            CHECK(build_config(signed_coordinate).has_value());
        }

        SUBCASE("finger identifiers and pain levels are enum-ranged integers") {
            for (const std::int64_t invalid : {std::int64_t{-1}, std::int64_t{10}}) {
                ConfigDraft fingers = valid_config_draft();
                fingers.metric.fingers[2] = invalid;
                const auto result = build_config(fingers);
                REQUIRE_FALSE(result.has_value());
                CHECK_EQ(result.error().code, CoreErrorCode::OutOfRange);
                CHECK_EQ(result.error().context.field_path, "metric.fingers[2]");
            }

            ConfigDraft base = valid_config_draft();
            base.metric.finger_bases[5][0] = NAN_VALUE;
            const auto base_result = build_config(base);
            REQUIRE_FALSE(base_result.has_value());
            CHECK_EQ(base_result.error().code, CoreErrorCode::NotFinite);
            CHECK_EQ(base_result.error().context.field_path, "metric.finger_bases[5].x");

            for (const std::int64_t invalid : {std::int64_t{-1}, std::int64_t{5}}) {
                ConfigDraft pain_levels = valid_config_draft();
                pain_levels.metric.pain_levels[3][4] = invalid;
                const auto result = build_config(pain_levels);
                REQUIRE_FALSE(result.has_value());
                CHECK_EQ(result.error().code, CoreErrorCode::OutOfRange);
                CHECK_EQ(result.error().context.field_path, "metric.pain_levels[3][4]");
            }

            ConfigDraft negative_pain_cost = valid_config_draft();
            negative_pain_cost.metric.pain_costs[2] = -1.0;
            const auto negative_pain_cost_result = build_config(negative_pain_cost);
            REQUIRE_FALSE(negative_pain_cost_result.has_value());
            CHECK_EQ(negative_pain_cost_result.error().code, CoreErrorCode::OutOfRange);
            CHECK_EQ(negative_pain_cost_result.error().context.field_path, "metric.pain_costs[2]");

            ConfigDraft infinite_pain_cost = valid_config_draft();
            infinite_pain_cost.metric.pain_costs[4] = INF_VALUE;
            const auto infinite_pain_cost_result = build_config(infinite_pain_cost);
            REQUIRE_FALSE(infinite_pain_cost_result.has_value());
            CHECK_EQ(infinite_pain_cost_result.error().code, CoreErrorCode::NotFinite);
            CHECK_EQ(infinite_pain_cost_result.error().context.field_path, "metric.pain_costs[4]");
        }
    }

    TEST_CASE("invalid threshold values are located by field path") {
        SUBCASE("negative or non-finite ratios are rejected") {
            ConfigDraft use_limit = valid_config_draft();
            use_limit.limits.finger_use_limits[2] = -0.1;
            const auto use_result = build_config(use_limit);
            REQUIRE_FALSE(use_result.has_value());
            CHECK_EQ(use_result.error().category, CoreErrorCategory::InvalidConfig);
            CHECK_EQ(use_result.error().code, CoreErrorCode::OutOfRange);
            CHECK_EQ(use_result.error().context.field_path, "limits.finger_use_limits[2]");

            ConfigDraft move_limit = valid_config_draft();
            move_limit.limits.finger_mov_limits[7] = NAN_VALUE;
            const auto move_result = build_config(move_limit);
            REQUIRE_FALSE(move_result.has_value());
            CHECK_EQ(move_result.error().code, CoreErrorCode::NotFinite);
            CHECK_EQ(move_result.error().context.field_path, "limits.finger_mov_limits[7]");

            ConfigDraft hand_use = valid_config_draft();
            hand_use.limits.hand_use_imbalance_limit = -0.01;
            const auto hand_use_result = build_config(hand_use);
            REQUIRE_FALSE(hand_use_result.has_value());
            CHECK_EQ(hand_use_result.error().code, CoreErrorCode::OutOfRange);
            CHECK_EQ(hand_use_result.error().context.field_path, "limits.hand_use_imbalance_limit");

            ConfigDraft hand_move = valid_config_draft();
            hand_move.limits.hand_mov_imbalance_limit = INF_VALUE;
            const auto hand_move_result = build_config(hand_move);
            REQUIRE_FALSE(hand_move_result.has_value());
            CHECK_EQ(hand_move_result.error().code, CoreErrorCode::NotFinite);
            CHECK_EQ(hand_move_result.error().context.field_path, "limits.hand_mov_imbalance_limit");
        }

        SUBCASE("discrete limits are bounded integers") {
            for (const std::int64_t invalid : {std::int64_t{-1}, std::int64_t{5}}) {
                ConfigDraft draft = valid_config_draft();
                draft.limits.allowed_pain_level = invalid;
                const auto result = build_config(draft);
                REQUIRE_FALSE(result.has_value());
                CHECK_EQ(result.error().code, CoreErrorCode::OutOfRange);
                CHECK_EQ(result.error().context.field_path, "limits.allowed_pain_level");
            }

            for (const std::int64_t invalid : {std::int64_t{-2}, std::int64_t{0}}) {
                ConfigDraft draft = valid_config_draft();
                draft.limits.top_k_ngrams = invalid;
                const auto result = build_config(draft);
                REQUIRE_FALSE(result.has_value());
                CHECK_EQ(result.error().code, CoreErrorCode::OutOfRange);
                CHECK_EQ(result.error().context.field_path, "limits.top_k_ngrams");
            }
        }
    }

    TEST_CASE("weights must be finite and non-negative without being renormalized") {
        SUBCASE("invalid entries") {
            ConfigDraft negative = valid_config_draft();
            negative.weights.weights[0][0] = -0.5;
            const auto negative_result = build_config(negative);
            REQUIRE_FALSE(negative_result.has_value());
            CHECK_EQ(negative_result.error().category, CoreErrorCategory::InvalidConfig);
            CHECK_EQ(negative_result.error().code, CoreErrorCode::OutOfRange);
            CHECK_EQ(negative_result.error().context.field_path, "weights.chinese.key_cost");

            ConfigDraft nan = valid_config_draft();
            nan.weights.weights[1][1] = NAN_VALUE;
            const auto nan_result = build_config(nan);
            REQUIRE_FALSE(nan_result.has_value());
            CHECK_EQ(nan_result.error().code, CoreErrorCode::NotFinite);
            CHECK_EQ(nan_result.error().context.field_path, "weights.english.dis_cost");

            ConfigDraft infinite = valid_config_draft();
            infinite.weights.weights[1][2] = INF_VALUE;
            const auto infinite_result = build_config(infinite);
            REQUIRE_FALSE(infinite_result.has_value());
            CHECK_EQ(infinite_result.error().code, CoreErrorCode::NotFinite);
            CHECK_EQ(infinite_result.error().context.field_path, "weights.english.seq_cost");
        }
    }

    TEST_CASE("engine settings are required positive shapes with the documented lower bounds") {
        SUBCASE("minimum accepted values") {
            ConfigDraft draft = valid_config_draft();
            draft.engine = EngineConfigDraft{
                .population_size = 1,
                .max_epochs = 0,
                .epoch_stagnation_limit = 1,
                .max_restarts = 0,
            };
            const auto result = build_config(draft);
            REQUIRE(result.has_value());
        CHECK_EQ(result->engine().population_size(), 1uz);
        CHECK_EQ(result->engine().max_epochs(), 0uz);
        CHECK_EQ(result->engine().epoch_stagnation_limit(), 1uz);
        CHECK_EQ(result->engine().max_restarts(), 0uz);
        }

        SUBCASE("zero population, negative epochs, zero stagnation and negative restarts") {
            ConfigDraft population = valid_config_draft();
            population.engine.population_size = 0;
            const auto population_result = build_config(population);
            REQUIRE_FALSE(population_result.has_value());
            CHECK_EQ(population_result.error().category, CoreErrorCategory::InvalidConfig);
            CHECK_EQ(population_result.error().code, CoreErrorCode::OutOfRange);
            CHECK_EQ(population_result.error().context.field_path, "engine.population_size");

            ConfigDraft epochs = valid_config_draft();
            epochs.engine.max_epochs = -1;
            const auto epochs_result = build_config(epochs);
            REQUIRE_FALSE(epochs_result.has_value());
            CHECK_EQ(epochs_result.error().code, CoreErrorCode::OutOfRange);
            CHECK_EQ(epochs_result.error().context.field_path, "engine.max_epochs");

            ConfigDraft stagnation = valid_config_draft();
            stagnation.engine.epoch_stagnation_limit = 0;
            const auto stagnation_result = build_config(stagnation);
            REQUIRE_FALSE(stagnation_result.has_value());
            CHECK_EQ(stagnation_result.error().code, CoreErrorCode::OutOfRange);
            CHECK_EQ(stagnation_result.error().context.field_path, "engine.epoch_stagnation_limit");

            ConfigDraft restarts = valid_config_draft();
            restarts.engine.max_restarts = -1;
            const auto restarts_result = build_config(restarts);
            REQUIRE_FALSE(restarts_result.has_value());
            CHECK_EQ(restarts_result.error().code, CoreErrorCode::OutOfRange);
            CHECK_EQ(restarts_result.error().context.field_path, "engine.max_restarts");
        }
    }

    TEST_CASE("configuration validation reports the first failing part in order") {
        ConfigDraft metric_and_limits = valid_config_draft();
        metric_and_limits.metric.key_costs[0] = -1.0;
        metric_and_limits.limits.top_k_ngrams = 0;
        const auto metric_result = build_config(metric_and_limits);
        REQUIRE_FALSE(metric_result.has_value());
        CHECK_EQ(metric_result.error().context.field_path, "metric.key_costs[0]");

        ConfigDraft limits_and_weights = valid_config_draft();
        limits_and_weights.limits.allowed_pain_level = 9;
        limits_and_weights.weights.weights[0][0] = -1.0;
        const auto limits_result = build_config(limits_and_weights);
        REQUIRE_FALSE(limits_result.has_value());
        CHECK_EQ(limits_result.error().context.field_path, "limits.allowed_pain_level");

        ConfigDraft weights_and_engine = valid_config_draft();
        weights_and_engine.weights.weights[0][0] = -1.0;
        weights_and_engine.engine.population_size = 0;
        const auto weights_result = build_config(weights_and_engine);
        REQUIRE_FALSE(weights_result.has_value());
        CHECK_EQ(weights_result.error().context.field_path, "weights.chinese.key_cost");
    }

}
