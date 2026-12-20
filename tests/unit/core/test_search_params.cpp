#include <doctest.h>

#include <cstdint>
#include <limits>

#include "core/errors.hpp"
#include "core/search.hpp"

namespace {

using namespace clubmoss;

const fp NAN_VALUE = std::numeric_limits<fp>::quiet_NaN();
const fp INF_VALUE = std::numeric_limits<fp>::infinity();

} // anonymous namespace

TEST_SUITE("search-params") {

    TEST_CASE("public search defaults are exposed on the parameter value") {
        CHECK_EQ(DEFAULT_SEED, 0ULL);
        CHECK_EQ(DEFAULT_EVALUATION_BUDGET, 4800uz);
        CHECK_EQ(DEFAULT_TOP_K, 5uz);
        CHECK_EQ(DEFAULT_FLAW_PENALTY, doctest::Approx(0.01));

        const SearchParams params{};
        CHECK_EQ(params.seed, 0ULL);
        CHECK_EQ(params.evaluation_budget, 4800uz);
        CHECK_EQ(params.top_k, 5uz);
        CHECK_EQ(params.flaw_penalty, doctest::Approx(0.01));
        CHECK_FALSE(params.time_limit_ms.has_value());
        CHECK(validate_search_params(params).has_value());
    }

    TEST_CASE("zero budget and zero top-k are rejected with distinct codes") {
        SearchParams budget{};
        budget.evaluation_budget = 0;
        const auto budget_result = validate_search_params(budget);
        REQUIRE_FALSE(budget_result.has_value());
        CHECK_EQ(budget_result.error().category, CoreErrorCategory::InvalidSearchParams);
        CHECK_EQ(budget_result.error().code, CoreErrorCode::BudgetNotPositive);
        CHECK_EQ(budget_result.error().context.field_path, "search.evaluation_budget");

        SearchParams top_k{};
        top_k.top_k = 0;
        const auto top_k_result = validate_search_params(top_k);
        REQUIRE_FALSE(top_k_result.has_value());
        CHECK_EQ(top_k_result.error().category, CoreErrorCategory::InvalidSearchParams);
        CHECK_EQ(top_k_result.error().code, CoreErrorCode::TopKNotPositive);
        CHECK_EQ(top_k_result.error().context.field_path, "search.top_k");
    }

    TEST_CASE("flaw penalty must be finite and non-negative") {
        for (const fp invalid : {fp{-0.01}, NAN_VALUE, INF_VALUE, -INF_VALUE}) {
            SearchParams params{};
            params.flaw_penalty = invalid;
            const auto result = validate_search_params(params);
            REQUIRE_FALSE(result.has_value());
            CHECK_EQ(result.error().category, CoreErrorCategory::InvalidSearchParams);
            CHECK_EQ(result.error().code, CoreErrorCode::FlawPenaltyInvalid);
            CHECK_EQ(result.error().context.field_path, "search.flaw_penalty");
        }

        SearchParams zero{};
        zero.flaw_penalty = 0.0;
        CHECK(validate_search_params(zero).has_value());
        SearchParams large{};
        large.flaw_penalty = 1.0e9;
        CHECK(validate_search_params(large).has_value());
    }

    TEST_CASE("an optional time limit must be positive when present") {
        SearchParams zero{};
        zero.time_limit_ms = 0;
        const auto zero_result = validate_search_params(zero);
        REQUIRE_FALSE(zero_result.has_value());
        CHECK_EQ(zero_result.error().category, CoreErrorCategory::InvalidSearchParams);
        CHECK_EQ(zero_result.error().code, CoreErrorCode::TimeLimitNotPositive);
        CHECK_EQ(zero_result.error().context.field_path, "search.time_limit_ms");

        SearchParams one{};
        one.time_limit_ms = 1;
        CHECK(validate_search_params(one).has_value());
        SearchParams absent{};
        CHECK(validate_search_params(absent).has_value());
    }

    TEST_CASE("extreme accepted values are valid and validation reports fields in order") {
        SearchParams valid{};
        valid.seed = std::numeric_limits<std::uint64_t>::max();
        valid.evaluation_budget = 1;
        valid.top_k = 1;
        valid.flaw_penalty = 0.0;
        valid.time_limit_ms = std::numeric_limits<std::uint64_t>::max();
        CHECK(validate_search_params(valid).has_value());

        SearchParams all_invalid{};
        all_invalid.evaluation_budget = 0;
        all_invalid.top_k = 0;
        all_invalid.flaw_penalty = -1.0;
        all_invalid.time_limit_ms = 0;
        const auto budget_first = validate_search_params(all_invalid);
        REQUIRE_FALSE(budget_first.has_value());
        CHECK_EQ(budget_first.error().code, CoreErrorCode::BudgetNotPositive);

        all_invalid.evaluation_budget = 1;
        const auto top_k_second = validate_search_params(all_invalid);
        REQUIRE_FALSE(top_k_second.has_value());
        CHECK_EQ(top_k_second.error().code, CoreErrorCode::TopKNotPositive);

        all_invalid.top_k = 1;
        const auto penalty_third = validate_search_params(all_invalid);
        REQUIRE_FALSE(penalty_third.has_value());
        CHECK_EQ(penalty_third.error().code, CoreErrorCode::FlawPenaltyInvalid);

        all_invalid.flaw_penalty = 0.01;
        const auto time_fourth = validate_search_params(all_invalid);
        REQUIRE_FALSE(time_fourth.has_value());
        CHECK_EQ(time_fourth.error().code, CoreErrorCode::TimeLimitNotPositive);
    }

}
