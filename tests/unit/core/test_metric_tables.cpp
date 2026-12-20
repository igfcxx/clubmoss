#include <doctest.h>

#include <cmath>
#include <cstdint>

#include "_test_fixture_helpers.hpp"
#include "core/config.hpp"
#include "core/problem.hpp"
#include "core/types.hpp"

namespace {

using namespace clubmoss;
using namespace clubmoss::testing;

} // anonymous namespace

TEST_SUITE("metric-tables") {

    TEST_CASE("distances and base travel are derived from configured coordinates and fingers") {
        const auto config_result = build_config(valid_config_draft());
        REQUIRE(config_result.has_value());
        const MetricTables tables = MetricTables::from_metric(config_result->metric());

        CHECK_EQ(tables.distance_between(KeyPos::from_index(0), KeyPos::from_index(0)), doctest::Approx(0.0));
        CHECK_EQ(tables.distance_between(KeyPos::from_index(0), KeyPos::from_index(1)), doctest::Approx(1.0));
        CHECK_EQ(
            tables.distance_between(KeyPos::from_index(0), KeyPos::from_index(10)),
            doctest::Approx(std::sqrt(1.0625))
        );
        CHECK_EQ(
            tables.distance_between(KeyPos::from_index(0), KeyPos::from_index(21)),
            doctest::Approx(std::sqrt(7.0625))
        );
        CHECK_EQ(
            tables.distance_between(KeyPos::from_index(10), KeyPos::from_index(25)),
            doctest::Approx(std::sqrt(31.25))
        );
        CHECK_EQ(
            tables.distance_between(KeyPos::from_index(21), KeyPos::from_index(0)),
            tables.distance_between(KeyPos::from_index(0), KeyPos::from_index(21))
        );

        CHECK_EQ(tables.base_travel(KeyPos::from_index(0)), doctest::Approx(1.0));
        CHECK_EQ(tables.base_travel(KeyPos::from_index(10)), doctest::Approx(0.25));
        CHECK_EQ(tables.base_travel(KeyPos::from_index(20)), doctest::Approx(1.25));
        CHECK_EQ(tables.base_travel(KeyPos::from_index(4)), doctest::Approx(std::sqrt(2.0)));
        CHECK_EQ(tables.base_travel(KeyPos::from_index(5)), doctest::Approx(std::sqrt(2.0)));
        CHECK_EQ(tables.base_travel(KeyPos::from_index(14)), doctest::Approx(1.25));
        CHECK_EQ(tables.base_travel(KeyPos::from_index(15)), doctest::Approx(0.75));
        CHECK_EQ(tables.base_travel(KeyPos::from_index(24)), doctest::Approx(std::sqrt(4.0625)));
        CHECK_EQ(tables.base_travel(KeyPos::from_index(29)), doctest::Approx(1.25));
    }

    TEST_CASE("finger and hand attribution come from the configured position-to-finger table") {
        ConfigDraft draft = valid_config_draft();
        const auto config_result = build_config(draft);
        REQUIRE(config_result.has_value());
        const MetricTables tables = MetricTables::from_metric(config_result->metric());

        CHECK_EQ(tables.finger_at(KeyPos::from_index(0)), Finger::LeftPinky);
        CHECK_EQ(tables.finger_at(KeyPos::from_index(4)), Finger::LeftIndex);
        CHECK_EQ(tables.finger_at(KeyPos::from_index(5)), Finger::RightIndex);
        CHECK_EQ(tables.finger_at(KeyPos::from_index(9)), Finger::RightPinky);
        CHECK_EQ(tables.finger_at(KeyPos::from_index(14)), Finger::LeftIndex);
        CHECK_EQ(tables.finger_at(KeyPos::from_index(15)), Finger::RightIndex);
        CHECK_EQ(tables.finger_at(KeyPos::from_index(24)), Finger::LeftIndex);
        CHECK_EQ(tables.finger_at(KeyPos::from_index(25)), Finger::RightIndex);
        CHECK_EQ(tables.finger_at(KeyPos::from_index(29)), Finger::RightPinky);

        CHECK(tables.is_left_hand(KeyPos::from_index(0)));
        CHECK(tables.is_left_hand(KeyPos::from_index(4)));
        CHECK_FALSE(tables.is_left_hand(KeyPos::from_index(5)));
        CHECK(tables.is_left_hand(KeyPos::from_index(14)));
        CHECK_FALSE(tables.is_left_hand(KeyPos::from_index(15)));
        CHECK(tables.is_left_hand(KeyPos::from_index(24)));
        CHECK_FALSE(tables.is_left_hand(KeyPos::from_index(25)));
        CHECK_FALSE(tables.is_left_hand(KeyPos::from_index(29)));

        // The tables are driven by the configured IDs, not by column numbers.
        draft.metric.fingers[0] = static_cast<std::int64_t>(Finger::RightThumb);
        draft.metric.fingers[4] = static_cast<std::int64_t>(Finger::LeftThumb);
        const auto reconfigured_result = build_config(draft);
        REQUIRE(reconfigured_result.has_value());
        const MetricTables reconfigured = MetricTables::from_metric(reconfigured_result->metric());
        CHECK_EQ(reconfigured.finger_at(KeyPos::from_index(0)), Finger::RightThumb);
        CHECK_FALSE(reconfigured.is_left_hand(KeyPos::from_index(0)));
        CHECK_EQ(reconfigured.finger_at(KeyPos::from_index(4)), Finger::LeftThumb);
        CHECK(reconfigured.is_left_hand(KeyPos::from_index(4)));
        CHECK_EQ(reconfigured.finger_at(KeyPos::from_index(5)), Finger::RightIndex);
    }

    TEST_CASE("pain lookup is position-indexed and directed, with costs mapped from configured levels") {
        ConfigDraft draft = valid_config_draft();
        draft.metric.pain_levels[0][3] = 4;
        draft.metric.pain_levels[3][0] = 2;
        draft.metric.pain_levels[29][5] = 3;
        const auto config_result = build_config(draft);
        REQUIRE(config_result.has_value());
        const MetricTables tables = MetricTables::from_metric(config_result->metric());

        CHECK_EQ(tables.pain_level_between(KeyPos::from_index(0), KeyPos::from_index(3)), PainLevel::Extreme);
        CHECK_EQ(tables.pain_cost_between(KeyPos::from_index(0), KeyPos::from_index(3)), doctest::Approx(8.0));
        CHECK_EQ(tables.pain_level_between(KeyPos::from_index(3), KeyPos::from_index(0)), PainLevel::Moderate);
        CHECK_EQ(tables.pain_cost_between(KeyPos::from_index(3), KeyPos::from_index(0)), doctest::Approx(2.0));
        CHECK_EQ(tables.pain_level_between(KeyPos::from_index(29), KeyPos::from_index(5)), PainLevel::Severe);
        CHECK_EQ(tables.pain_cost_between(KeyPos::from_index(29), KeyPos::from_index(5)), doctest::Approx(4.0));
        CHECK_EQ(tables.pain_level_between(KeyPos::from_index(1), KeyPos::from_index(2)), PainLevel::No);
        CHECK_EQ(tables.pain_cost_between(KeyPos::from_index(1), KeyPos::from_index(2)), doctest::Approx(0.0));

        CHECK_EQ(tables.pain_cost_of(PainLevel::No), doctest::Approx(0.0));
        CHECK_EQ(tables.pain_cost_of(PainLevel::Mild), doctest::Approx(1.0));
        CHECK_EQ(tables.pain_cost_of(PainLevel::Moderate), doctest::Approx(2.0));
        CHECK_EQ(tables.pain_cost_of(PainLevel::Severe), doctest::Approx(4.0));
        CHECK_EQ(tables.pain_cost_of(PainLevel::Extreme), doctest::Approx(8.0));

        ConfigDraft remapped = draft;
        remapped.metric.pain_costs = {10.0, 11.0, 12.0, 13.0, 14.0};
        const auto remapped_result = build_config(remapped);
        REQUIRE(remapped_result.has_value());
        const MetricTables remapped_tables = MetricTables::from_metric(remapped_result->metric());
        CHECK_EQ(
            remapped_tables.pain_cost_between(KeyPos::from_index(0), KeyPos::from_index(3)),
            doctest::Approx(14.0)
        );
        CHECK_EQ(remapped_tables.pain_cost_of(PainLevel::Mild), doctest::Approx(11.0));
    }

    TEST_CASE("the problem carries the same derived tables as direct construction") {
        const auto problem_result = build_problem(valid_features(), valid_config_draft());
        REQUIRE(problem_result.has_value());
        const MetricTables direct = MetricTables::from_metric(problem_result->config().metric());

        for (uz a = 0; a < KEY_COUNT; ++a) {
            const KeyPos first = KeyPos::from_index(a);
            CHECK_EQ(problem_result->tables().base_travel(first), doctest::Approx(direct.base_travel(first)));
            CHECK_EQ(problem_result->tables().finger_at(first), direct.finger_at(first));
            CHECK_EQ(problem_result->tables().is_left_hand(first), direct.is_left_hand(first));
            for (uz b = 0; b < KEY_COUNT; ++b) {
                const KeyPos second = KeyPos::from_index(b);
                CHECK_EQ(
                    problem_result->tables().distance_between(first, second),
                    doctest::Approx(direct.distance_between(first, second))
                );
                CHECK_EQ(problem_result->tables().pain_level_between(first, second), PainLevel::No);
            }
        }
    }

}
