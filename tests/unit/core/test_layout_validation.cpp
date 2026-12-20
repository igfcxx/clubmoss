#include <doctest.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "core/layout.hpp"
#include "core/types.hpp"

namespace {

using namespace clubmoss;

auto letter_zone_draft(std::vector<std::int64_t> positions, std::vector<std::string> values) -> ZoneDraft {
    return ZoneDraft{.positions = std::move(positions), .values = std::move(values)};
}

auto qwerty_compatible_draft() -> LayoutDraft {
    LayoutDraft draft;
    draft.fixed_keys = {
        FixedKeyDraft{.pos = 29, .val = "/"},
        FixedKeyDraft{.pos = 19, .val = ";"},
        FixedKeyDraft{.pos = 27, .val = ","},
        FixedKeyDraft{.pos = 28, .val = "."},
    };
    draft.zones = {
        letter_zone_draft({21, 20, 23, 22}, {"X", "Z", "V", "C"}),
        letter_zone_draft(
            {9, 0, 1, 2, 3, 4, 5, 6, 7, 8, 10, 11, 12, 13, 14, 15, 16, 17, 18, 26, 25, 24},
            {"P", "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "A", "S", "D", "F", "G", "H", "J", "K", "L",
             "M", "N", "B"}
        ),
    };
    return draft;
}

auto error_category_of(const std::expected<LayoutPlan, CoreError>& result) -> CoreErrorCategory {
    REQUIRE_FALSE(result.has_value());
    return result.error().category;
}

} // anonymous namespace

TEST_SUITE("layout") {

    TEST_CASE("a valid layout draft is normalized and accepts QWERTY") {
        const auto result = LayoutPlan::build(qwerty_compatible_draft());
        REQUIRE(result.has_value());

        const LayoutPlan& plan = *result;
        REQUIRE_EQ(plan.fixed_keys().size(), 4uz);
        CHECK_EQ(plan.fixed_keys()[0].pos, KeyPos::from_index(19));
        CHECK_EQ(plan.fixed_keys()[0].val, KeyVal::from_raw(';'));
        CHECK_EQ(plan.fixed_keys()[3].pos, KeyPos::from_index(29));

        REQUIRE_EQ(plan.zones().size(), 2uz);
        const auto expected_big_positions = std::vector<KeyPos>{
            KeyPos::from_index(0),  KeyPos::from_index(1),  KeyPos::from_index(2),  KeyPos::from_index(3),
            KeyPos::from_index(4),  KeyPos::from_index(5),  KeyPos::from_index(6),  KeyPos::from_index(7),
            KeyPos::from_index(8),  KeyPos::from_index(9),  KeyPos::from_index(10), KeyPos::from_index(11),
            KeyPos::from_index(12), KeyPos::from_index(13), KeyPos::from_index(14), KeyPos::from_index(15),
            KeyPos::from_index(16), KeyPos::from_index(17), KeyPos::from_index(18), KeyPos::from_index(24),
            KeyPos::from_index(25), KeyPos::from_index(26),
        };
        CHECK_EQ(plan.zones()[0].positions, expected_big_positions);
        CHECK_EQ(plan.zones()[0].values, (std::vector<KeyVal>{
                                             KeyVal::from_raw('A'), KeyVal::from_raw('B'), KeyVal::from_raw('D'),
                                             KeyVal::from_raw('E'), KeyVal::from_raw('F'), KeyVal::from_raw('G'),
                                             KeyVal::from_raw('H'), KeyVal::from_raw('I'), KeyVal::from_raw('J'),
                                             KeyVal::from_raw('K'), KeyVal::from_raw('L'), KeyVal::from_raw('M'),
                                             KeyVal::from_raw('N'), KeyVal::from_raw('O'), KeyVal::from_raw('P'),
                                             KeyVal::from_raw('Q'), KeyVal::from_raw('R'), KeyVal::from_raw('S'),
                                             KeyVal::from_raw('T'), KeyVal::from_raw('U'), KeyVal::from_raw('W'),
                                             KeyVal::from_raw('Y'),
                                         }));
        CHECK_EQ(plan.zones()[1].positions, (std::vector<KeyPos>{
                                                KeyPos::from_index(20),
                                                KeyPos::from_index(21),
                                                KeyPos::from_index(22),
                                                KeyPos::from_index(23),
                                            }));
        CHECK_EQ(plan.zones()[1].values, (std::vector<KeyVal>{
                                             KeyVal::from_raw('C'),
                                             KeyVal::from_raw('V'),
                                             KeyVal::from_raw('X'),
                                             KeyVal::from_raw('Z'),
                                         }));
        CHECK_EQ(plan.zone_index_of(KeyPos::from_index(0)), 0uz);
        CHECK_EQ(plan.zone_index_of(KeyPos::from_index(21)), 1uz);
        CHECK_FALSE(plan.zone_index_of(KeyPos::from_index(19)).has_value());
        CHECK(plan.accepts(Layout::qwerty()));
        CHECK_FALSE(plan.check(Layout::qwerty()).has_value());
    }

    TEST_CASE("the first structural error in specification order is reported") {
        SUBCASE("an empty zone is rejected before its length mismatch") {
            auto draft = qwerty_compatible_draft();
            draft.zones[0] = letter_zone_draft({}, {"Z"});
            const auto result = LayoutPlan::build(draft);
            CHECK_EQ(error_category_of(result), CoreErrorCategory::InvalidConfig);
            CHECK_EQ(result.error().code, CoreErrorCode::EmptyZone);
            CHECK_EQ(result.error().context.zone_index, 0uz);
            CHECK_EQ(result.error().context.field_path, "layout.mutable_zones[0].positions");
        }

        SUBCASE("a singleton zone is rejected before its length mismatch") {
            auto draft = qwerty_compatible_draft();
            draft.zones[0] = letter_zone_draft({20}, {"Z", "X"});
            const auto result = LayoutPlan::build(draft);
            CHECK_EQ(error_category_of(result), CoreErrorCategory::InvalidConfig);
            CHECK_EQ(result.error().code, CoreErrorCode::SingletonZone);
            CHECK_EQ(result.error().context.zone_index, 0uz);
        }

        SUBCASE("a zone set mismatch is rejected") {
            auto draft = qwerty_compatible_draft();
            draft.zones[0] = letter_zone_draft({20, 21, 22}, {"Z", "X", "C", "V"});
            const auto result = LayoutPlan::build(draft);
            CHECK_EQ(error_category_of(result), CoreErrorCategory::InvalidConfig);
            CHECK_EQ(result.error().code, CoreErrorCode::ZoneSetMismatch);
            CHECK_EQ(result.error().context.zone_index, 0uz);
        }

        SUBCASE("a duplicate position is rejected with its location") {
            auto draft = qwerty_compatible_draft();
            draft.zones[0].positions = {20, 21, 21, 22};
            const auto result = LayoutPlan::build(draft);
            CHECK_EQ(error_category_of(result), CoreErrorCategory::InvalidConfig);
            CHECK_EQ(result.error().code, CoreErrorCode::DuplicateKeyPos);
            CHECK_EQ(result.error().context.zone_index, 0uz);
            CHECK_EQ(result.error().context.position, KeyPos::from_index(21));
            CHECK_EQ(result.error().context.element_index, 2uz);
            CHECK_EQ(result.error().context.field_path, "layout.mutable_zones[0].positions[2]");
        }

        SUBCASE("a duplicate value is rejected with its location") {
            auto draft = qwerty_compatible_draft();
            draft.fixed_keys[1].val = ".";
            const auto result = LayoutPlan::build(draft);
            CHECK_EQ(error_category_of(result), CoreErrorCategory::InvalidConfig);
            CHECK_EQ(result.error().code, CoreErrorCode::DuplicateKeyVal);
            CHECK_EQ(result.error().context.value, KeyVal::from_raw('.'));
            CHECK_EQ(result.error().context.entry_index, 3uz);
            CHECK_EQ(result.error().context.field_path, "layout.fixed_keys[3].val");
        }

        SUBCASE("missing coverage is rejected after duplicate checks") {
            auto draft = qwerty_compatible_draft();
            draft.zones[1].values.pop_back();
            draft.zones[1].positions.pop_back();
            const auto result = LayoutPlan::build(draft);
            CHECK_EQ(error_category_of(result), CoreErrorCategory::InvalidConfig);
            CHECK_EQ(result.error().code, CoreErrorCode::IncompleteCoverage);
            CHECK_EQ(result.error().context.position, KeyPos::from_index(24));
        }

        SUBCASE("an empty later zone outranks an earlier singleton") {
            auto draft = qwerty_compatible_draft();
            draft.zones[0] = letter_zone_draft({20}, {"Z"});
            draft.zones[1] = letter_zone_draft({}, {});
            const auto result = LayoutPlan::build(draft);
            CHECK_EQ(error_category_of(result), CoreErrorCategory::InvalidConfig);
            CHECK_EQ(result.error().code, CoreErrorCode::EmptyZone);
            CHECK_EQ(result.error().context.zone_index, 1uz);
            CHECK_EQ(result.error().context.field_path, "layout.mutable_zones[1].positions");
        }

        SUBCASE("a later singleton outranks an earlier length mismatch") {
            auto draft = qwerty_compatible_draft();
            draft.zones[0] = letter_zone_draft({20, 21, 22, 23}, {"X", "Z", "V"});
            draft.zones[1] = letter_zone_draft({0}, {"A"});
            const auto result = LayoutPlan::build(draft);
            CHECK_EQ(error_category_of(result), CoreErrorCategory::InvalidConfig);
            CHECK_EQ(result.error().code, CoreErrorCode::SingletonZone);
            CHECK_EQ(result.error().context.zone_index, 1uz);
            CHECK_EQ(result.error().context.field_path, "layout.mutable_zones[1].positions");
        }

        SUBCASE("a later length mismatch outranks an earlier duplicate position") {
            auto draft = qwerty_compatible_draft();
            draft.zones[0].positions = {20, 21, 21, 22};
            draft.zones[1].values.pop_back();
            const auto result = LayoutPlan::build(draft);
            CHECK_EQ(error_category_of(result), CoreErrorCategory::InvalidConfig);
            CHECK_EQ(result.error().code, CoreErrorCode::ZoneSetMismatch);
            CHECK_EQ(result.error().context.zone_index, 1uz);
            CHECK_EQ(result.error().context.field_path, "layout.mutable_zones[1].positions");
        }

        SUBCASE("a duplicate position outranks a duplicate value elsewhere") {
            auto draft = qwerty_compatible_draft();
            draft.fixed_keys[1].val = ".";
            draft.zones[0].positions = {20, 21, 21, 22};
            const auto result = LayoutPlan::build(draft);
            CHECK_EQ(error_category_of(result), CoreErrorCategory::InvalidConfig);
            CHECK_EQ(result.error().code, CoreErrorCode::DuplicateKeyPos);
            CHECK_EQ(result.error().context.zone_index, 0uz);
            CHECK_EQ(result.error().context.position, KeyPos::from_index(21));
            CHECK_EQ(result.error().context.element_index, 2uz);
            CHECK_EQ(result.error().context.field_path, "layout.mutable_zones[0].positions[2]");
        }

        SUBCASE("a duplicate position in a later zone outranks a duplicate value in an earlier zone") {
            auto draft = qwerty_compatible_draft();
            draft.zones[0].values = {"Z", "Z", "C", "V"};
            draft.zones[1].positions[10] = draft.zones[1].positions[0];
            const auto result = LayoutPlan::build(draft);
            CHECK_EQ(error_category_of(result), CoreErrorCategory::InvalidConfig);
            CHECK_EQ(result.error().code, CoreErrorCode::DuplicateKeyPos);
            CHECK_EQ(result.error().context.zone_index, 1uz);
            CHECK_EQ(result.error().context.position, KeyPos::from_index(9));
            CHECK_EQ(result.error().context.element_index, 10uz);
            CHECK_EQ(result.error().context.field_path, "layout.mutable_zones[1].positions[10]");
        }

        SUBCASE("a duplicate value outranks missing coverage") {
            auto draft = qwerty_compatible_draft();
            draft.zones[0].values = {"Z", "Z", "C", "V"};
            draft.zones[1].positions.pop_back();
            draft.zones[1].values.pop_back();
            const auto result = LayoutPlan::build(draft);
            CHECK_EQ(error_category_of(result), CoreErrorCategory::InvalidConfig);
            CHECK_EQ(result.error().code, CoreErrorCode::DuplicateKeyVal);
            CHECK_EQ(result.error().context.zone_index, 0uz);
            CHECK_EQ(result.error().context.element_index, 1uz);
            CHECK_EQ(result.error().context.field_path, "layout.mutable_zones[0].values[1]");
        }
    }

    TEST_CASE("out-of-domain raw layout entries are rejected as config errors") {
        SUBCASE("negative and oversized positions") {
            auto draft = qwerty_compatible_draft();
            draft.fixed_keys[0].pos = -1;
            const auto negative = LayoutPlan::build(draft);
            CHECK_EQ(error_category_of(negative), CoreErrorCategory::InvalidConfig);
            CHECK_EQ(negative.error().code, CoreErrorCode::InvalidKeyPosition);
            CHECK_EQ(negative.error().context.field_path, "layout.fixed_keys[0].pos");
            CHECK_EQ(negative.error().context.entry_index, 0uz);

            draft.fixed_keys[0].pos = 30;
            const auto oversized = LayoutPlan::build(draft);
            CHECK_EQ(error_category_of(oversized), CoreErrorCategory::InvalidConfig);
            CHECK_EQ(oversized.error().code, CoreErrorCode::InvalidKeyPosition);
        }

        SUBCASE("unknown and lowercase values are rejected") {
            auto unknown_draft = qwerty_compatible_draft();
            unknown_draft.zones[0].values[0] = "?";
            const auto unknown = LayoutPlan::build(unknown_draft);
            CHECK_EQ(error_category_of(unknown), CoreErrorCategory::InvalidConfig);
            CHECK_EQ(unknown.error().code, CoreErrorCode::InvalidKeyValue);
            CHECK_EQ(unknown.error().context.zone_index, 0uz);
            CHECK_EQ(unknown.error().context.element_index, 0uz);
            CHECK_EQ(unknown.error().context.field_path, "layout.mutable_zones[0].values[0]");

            auto lowercase_draft = qwerty_compatible_draft();
            lowercase_draft.fixed_keys[0].val = "x";
            const auto lowercase = LayoutPlan::build(lowercase_draft);
            CHECK_EQ(error_category_of(lowercase), CoreErrorCategory::InvalidConfig);
            CHECK_EQ(lowercase.error().code, CoreErrorCode::InvalidKeyValue);
            CHECK_EQ(lowercase.error().context.entry_index, 0uz);
        }
    }

    TEST_CASE("any permutation inside a zone is accepted while cross-zone moves are rejected") {
        const auto plan_result = LayoutPlan::build(qwerty_compatible_draft());
        REQUIRE(plan_result.has_value());

        auto values = Layout::qwerty().values();
        std::swap(values[20], values[23]);
        std::swap(values[0], values[18]);
        const auto permuted = Layout::from_values(values);
        REQUIRE(permuted.has_value());
        CHECK(plan_result->accepts(*permuted));

        std::swap(values[20], values[0]);
        const auto crossed = Layout::from_values(values);
        REQUIRE(crossed.has_value());
        CHECK_FALSE(plan_result->accepts(*crossed));
        const auto violation = plan_result->check(*crossed);
        REQUIRE(violation.has_value());
        CHECK_EQ(violation->code, CoreErrorCode::ZoneValueMismatch);
        CHECK_EQ(violation->zone_index, 0uz);
        CHECK_EQ(violation->position, KeyPos::from_index(0));
        CHECK_EQ(violation->value, KeyVal::from_raw('V'));
    }

    TEST_CASE("a layout is a bijection and a moved fixed key is reported") {
        const auto qwerty = Layout::qwerty();
        CHECK_EQ(qwerty.val_at(KeyPos::from_index(0)), KeyVal::from_raw('Q'));
        CHECK_EQ(qwerty.pos_of(KeyVal::from_raw(';')), KeyPos::from_index(19));
        CHECK_EQ(qwerty.raw_values()[29], '/');

        auto duplicate = qwerty.values();
        duplicate[1] = duplicate[0];
        CHECK_FALSE(Layout::from_values(duplicate).has_value());

        const auto plan_result = LayoutPlan::build(qwerty_compatible_draft());
        REQUIRE(plan_result.has_value());
        auto values = qwerty.values();
        std::swap(values[19], values[10]);
        const auto moved_fixed = Layout::from_values(values);
        REQUIRE(moved_fixed.has_value());
        const auto violation = plan_result->check(*moved_fixed);
        REQUIRE(violation.has_value());
        CHECK_EQ(violation->code, CoreErrorCode::FixedKeyMismatch);
        CHECK_EQ(violation->position, KeyPos::from_index(19));
        CHECK_EQ(violation->value, KeyVal::from_raw('A'));
    }
}
