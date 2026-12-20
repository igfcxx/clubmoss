#include <doctest.h>

#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

#include "core/config.hpp"
#include "core/errors.hpp"
#include "core/layout.hpp"
#include "core/metric.hpp"
#include "core/problem.hpp"

#include "_test_fixture_helpers.hpp"

namespace {

using namespace clubmoss;
using namespace clubmoss::testing;

auto char_table(std::vector<std::pair<char, std::int64_t>> counts) -> CharTableDraft {
    std::int64_t total = 0;
    for (const auto& [key, count] : counts) {
        total += count;
    }
    return CharTableDraft{
        .total_occurrences = total,
        .retained_occurrences = total,
        .entries = char_counts(std::move(counts)),
    };
}

auto gram_table(std::vector<GramCountDraft> entries) -> GramTableDraft {
    std::int64_t total = 0;
    for (const GramCountDraft& entry : entries) {
        total += entry.count;
    }
    return GramTableDraft{
        .total_occurrences = total,
        .retained_occurrences = total,
        .entries = std::move(entries),
    };
}

auto make_features() -> BilingualFeatures {
    BilingualFeatures features;
    features.chinese.char_counts = char_table({{'A', 2}, {'B', 1}, {'C', 1}});
    features.chinese.pair_counts = gram_table({
        gram({" ", " "}, 2),
        gram({" ", "A"}, 1),
        gram({"B", "V"}, 1),
        gram({"B", "C"}, 1),
        gram({"A", "C"}, 3),
    });
    features.chinese.bigram_counts = gram_table({
        gram({"A", "B"}, 2),
        gram({"B", "C"}, 1),
    });
    features.chinese.trigram_counts = gram_table({gram({"A", "B", "C"}, 1)});

    features.english.char_counts = char_table({{'D', 1}, {'F', 1}, {'H', 1}});
    features.english.pair_counts = gram_table({
        gram({" ", " "}, 2),
        gram({" ", "F"}, 1),
        gram({"D", "F"}, 1),
        gram({"D", "H"}, 2),
    });
    features.english.bigram_counts = gram_table({
        gram({"D", "F"}, 1),
        gram({"D", "H"}, 2),
    });
    features.english.trigram_counts = gram_table({gram({"D", "F", "H"}, 1)});
    return features;
}

auto make_config() -> ConfigDraft {
    ConfigDraft config = valid_config_draft();
    config.metric.pain_levels = {};
    config.metric.pain_levels[10][24] = 2;
    config.metric.pain_levels[24][22] = 3;
    config.metric.pain_levels[12][13] = 1;
    config.metric.pain_levels[12][15] = 4;
    config.metric.pain_levels[13][15] = 2;
    return config;
}

auto make_problem() -> Problem {
    auto problem = build_problem(make_features(), make_config());
    REQUIRE(problem.has_value());
    return std::move(*problem);
}

auto make_pair_problem(std::vector<GramCountDraft> pairs) -> Problem {
    BilingualFeatures features = valid_features();
    features.chinese.char_counts = char_table({{'A', 1}});
    features.chinese.pair_counts = gram_table(std::move(pairs));
    features.chinese.bigram_counts = gram_table({gram({"A", "B"}, 1)});
    features.chinese.trigram_counts = gram_table({gram({"A", "B", "A"}, 1)});
    auto problem = build_problem(features, valid_config_draft());
    REQUIRE(problem.has_value());
    return std::move(*problem);
}

auto make_sequence_problem(
    std::vector<GramCountDraft> bigrams,
    std::vector<GramCountDraft> trigrams
) -> Problem {
    BilingualFeatures features = valid_features();
    features.chinese.char_counts = char_table({{'A', 1}});
    features.chinese.pair_counts = gram_table({gram({"B", "C"}, 1)});
    features.chinese.bigram_counts = gram_table(std::move(bigrams));
    features.chinese.trigram_counts = gram_table(std::move(trigrams));
    ConfigDraft config = valid_config_draft();
    config.metric.pain_levels = {};
    config.metric.pain_levels[10][24] = 2;
    config.metric.pain_levels[24][22] = 3;
    config.metric.pain_levels[10][22] = 4;
    auto problem = build_problem(features, config);
    REQUIRE(problem.has_value());
    return std::move(*problem);
}

} // anonymous namespace

TEST_SUITE("raw-costs") {

    TEST_CASE("raw costs for bilingual hand-calculated fixtures match expected values") {
        const Problem problem = make_problem();
        const Layout qwerty = Layout::qwerty();
        const auto chinese = compute_raw_costs(problem, qwerty, Language::Chinese);
        REQUIRE(chinese.has_value());
        CHECK_EQ(chinese->key_cost, doctest::Approx(17.0 / 4.0));
        CHECK_EQ(chinese->dis_cost, doctest::Approx((7.0 + std::sqrt(4.0625)) / 8.0));
        CHECK_EQ(chinese->seq_cost, doctest::Approx(20.0 / 3.0));
        CHECK_EQ(chinese->at(MetricId::KeyCost), doctest::Approx(17.0 / 4.0));
        CHECK_EQ(chinese->at(MetricId::DisCost), doctest::Approx((7.0 + std::sqrt(4.0625)) / 8.0));
        CHECK_EQ(chinese->at(MetricId::SeqCost), doctest::Approx(20.0 / 3.0));

        const auto english = compute_raw_costs(problem, qwerty, Language::English);
        REQUIRE(english.has_value());
        CHECK_EQ(english->key_cost, doctest::Approx(5.0 / 3.0));
        CHECK_EQ(english->dis_cost, doctest::Approx(11.0 / 24.0));
        CHECK_EQ(english->seq_cost, doctest::Approx(23.0 / 3.0));
    }

    TEST_CASE("raw key cost follows key positions rather than the qwerty layout") {
        const Problem problem = make_problem();
        auto values = Layout::qwerty().values();
        std::swap(values[10], values[24]);
        const auto swapped = Layout::from_values(values);
        REQUIRE(swapped.has_value());
        CHECK(problem.config().layout().accepts(*swapped));

        const auto chinese = compute_raw_costs(problem, *swapped, Language::Chinese);
        REQUIRE(chinese.has_value());
        CHECK_EQ(chinese->key_cost, doctest::Approx(25.0 / 4.0));
    }

    TEST_CASE("movement cost isolates double-space, space-press, same-finger and different-finger rules") {
        SUBCASE("two spaces contribute zero") {
            const Problem problem = make_pair_problem({gram({" ", " "}, 5)});
            const auto costs = compute_raw_costs(problem, Layout::qwerty(), Language::Chinese);
            REQUIRE(costs.has_value());
            CHECK_EQ(costs->dis_cost, doctest::Approx(0.0));
        }

        SUBCASE("a space and a key contribute that key's base travel") {
            const Problem problem = make_pair_problem({gram({" ", "A"}, 4)});
            const auto costs = compute_raw_costs(problem, Layout::qwerty(), Language::Chinese);
            REQUIRE(costs.has_value());
            CHECK_EQ(costs->dis_cost, doctest::Approx(0.25));
        }

        SUBCASE("two keys on the same finger contribute their coordinate distance") {
            const Problem problem = make_pair_problem({gram({"B", "V"}, 3)});
            const auto costs = compute_raw_costs(problem, Layout::qwerty(), Language::Chinese);
            REQUIRE(costs.has_value());
            CHECK_EQ(costs->dis_cost, doctest::Approx(1.0));
        }

        SUBCASE("two keys on different fingers contribute both base travels") {
            const Problem problem = make_pair_problem({gram({"A", "C"}, 2)});
            const auto costs = compute_raw_costs(problem, Layout::qwerty(), Language::Chinese);
            REQUIRE(costs.has_value());
            CHECK_EQ(costs->dis_cost, doctest::Approx(1.5));
        }
    }

    TEST_CASE("sequence cost sums bigrams and takes the larger adjacent segment for trigrams") {
        const Problem problem = make_sequence_problem(
            {gram({"B", "C"}, 3)},
            {gram({"A", "B", "C"}, 1)}
        );
        const auto costs = compute_raw_costs(problem, Layout::qwerty(), Language::Chinese);
        REQUIRE(costs.has_value());
        // Bigram B-C maps to severe (4); trigram A-B-C is max(A-B = 2, B-C = 4) = 4.
        CHECK_EQ(costs->seq_cost, doctest::Approx(8.0));
        CHECK_EQ(costs->key_cost, doctest::Approx(1.0));
    }

    TEST_CASE("raw costs treat keys and n-grams without statistics as zero") {
        const Problem problem = make_sequence_problem(
            {gram({"A", "B"}, 1)},
            {gram({"A", "B", "C"}, 1)}
        );
        auto costs = compute_raw_costs(problem, Layout::qwerty(), Language::Chinese);
        REQUIRE(costs.has_value());
        CHECK_EQ(costs->seq_cost, doctest::Approx(2.0 + 4.0));

        // A-C is absent from the bigram table and F is absent from the character table.
        BilingualFeatures features = valid_features();
        features.chinese.char_counts = char_table({{'A', 1}});
        features.chinese.pair_counts = gram_table({gram({"A", "B"}, 1)});
        features.chinese.bigram_counts = gram_table({gram({"A", "B"}, 1)});
        features.chinese.trigram_counts = gram_table({gram({"A", "B", "C"}, 1)});
        auto config = valid_config_draft();
        config.metric.pain_levels = {};
        config.metric.pain_levels[10][24] = 1;
        config.metric.pain_levels[24][22] = 3;
        config.metric.pain_levels[13][15] = 4;
        const auto sparse = build_problem(features, config);
        REQUIRE(sparse.has_value());
        costs = compute_raw_costs(*sparse, Layout::qwerty(), Language::Chinese);
        REQUIRE(costs.has_value());
        // Only bigram A-B (mild = 1) and trigram A-B-C (max(1, severe = 4) = 4) contribute.
        CHECK_EQ(costs->seq_cost, doctest::Approx(1.0 + 4.0));
        CHECK_EQ(costs->key_cost, doctest::Approx(1.0));
    }

    TEST_CASE("raw costs reject a layout that the problem's constraints do not accept") {
        const Problem problem = make_problem();
        auto values = Layout::qwerty().values();
        std::swap(values[28], values[29]);
        const auto rejected = Layout::from_values(values);
        REQUIRE(rejected.has_value());

        const auto result = compute_raw_costs(problem, *rejected, Language::Chinese);
        REQUIRE_FALSE(result.has_value());
        CHECK_EQ(result.error().category, CoreErrorCategory::InvalidLayout);
        CHECK_EQ(result.error().code, CoreErrorCode::LayoutNotAccepted);
        CHECK_EQ(result.error().context.position, KeyPos::from_index(28));
        REQUIRE(result.error().context.value.has_value());
        CHECK_EQ(result.error().context.value->raw(), '/');
    }

}
