#include <doctest.h>

#include <array>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "_test_evaluation_helpers.hpp"
#include "_test_fixture_helpers.hpp"
#include "core/calibration.hpp"
#include "core/config.hpp"
#include "core/errors.hpp"
#include "core/evaluation.hpp"
#include "core/layout.hpp"
#include "core/problem.hpp"
#include "core/ranking.hpp"

namespace {

using namespace clubmoss;
using namespace clubmoss::testing;

auto synthetic_evaluation(
    const fp total_score,
    const std::array<fp, METRIC_SLOT_COUNT> raw = {1.0, 1.0, 1.0, 1.0, 1.0, 1.0},
    const bool feasible = true
) -> Evaluation {
    Evaluation evaluation;
    evaluation.total_score = total_score;
    for (uz language = 0; language < LANGUAGE_COUNT; ++language) {
        evaluation.raw_costs[language].key_cost = raw[language * METRIC_COUNT + 0];
        evaluation.raw_costs[language].dis_cost = raw[language * METRIC_COUNT + 1];
        evaluation.raw_costs[language].seq_cost = raw[language * METRIC_COUNT + 2];
    }
    evaluation.feasible = feasible;
    if (not feasible) {
        evaluation.violation_count = 1;
        evaluation.vetoes[0].violations.push_back(VetoViolation{
            .rule = VetoRule::FingerUsage,
            .finger = Finger::LeftIndex,
            .actual = 0.9,
            .threshold = 0.5,
        });
    }
    return evaluation;
}

auto make_candidate(const Layout& layout, const fp total_score, const bool feasible = true) -> EvaluatedCandidate {
    return EvaluatedCandidate{
        .layout = layout,
        .evaluation = synthetic_evaluation(total_score, {1.0, 1.0, 1.0, 1.0, 1.0, 1.0}, feasible),
    };
}

auto swapped_layout(const uz first, const uz second) -> Layout {
    auto values = Layout::qwerty().values();
    std::swap(values[first], values[second]);
    return *Layout::from_values(values);
}

} // anonymous namespace

TEST_SUITE("ranking") {

    TEST_CASE("rank comparison follows total then bilingual raw costs then layout ASCII order") {
        const Layout qwerty = Layout::qwerty();
        const Layout swapped = swapped_layout(0, 1);
        REQUIRE(qwerty < swapped);

        SUBCASE("total score has the highest priority") {
            const EvaluatedCandidate better{
                swapped,
                synthetic_evaluation(0.5, {9.0, 9.0, 9.0, 9.0, 9.0, 9.0}),
            };
            const EvaluatedCandidate worse{
                qwerty,
                synthetic_evaluation(0.6, {0.0, 0.0, 0.0, 0.0, 0.0, 0.0}),
            };
            CHECK(rank_before(better, worse));
            CHECK_FALSE(rank_before(worse, better));
            CHECK_FALSE(rank_tied(better, worse));
        }

        SUBCASE("raw cost fields break ties in fixed bilingual slot order") {
            for (uz field = 0; field < METRIC_SLOT_COUNT; ++field) {
                std::array<fp, METRIC_SLOT_COUNT> left_raw{};
                left_raw.fill(1.0);
                left_raw[field] = 0.5;
                std::array<fp, METRIC_SLOT_COUNT> right_raw{};
                right_raw.fill(0.0);
                for (uz earlier = 0; earlier < field; ++earlier) {
                    right_raw[earlier] = 1.0;
                }
                right_raw[field] = 1.5;

                const EvaluatedCandidate left{swapped, synthetic_evaluation(1.0, left_raw)};
                const EvaluatedCandidate right{qwerty, synthetic_evaluation(1.0, right_raw)};
                CAPTURE(field);
                CHECK(rank_before(left, right));
                CHECK_FALSE(rank_before(right, left));
                CHECK_FALSE(rank_tied(left, right));
            }
        }

        SUBCASE("the complete layout ASCII sequence breaks remaining ties") {
            const EvaluatedCandidate qwerty_candidate{qwerty, synthetic_evaluation(1.0)};
            const EvaluatedCandidate swapped_candidate{swapped, synthetic_evaluation(1.0)};
            CHECK(rank_before(qwerty_candidate, swapped_candidate));
            CHECK_FALSE(rank_before(swapped_candidate, qwerty_candidate));
            CHECK_FALSE(rank_tied(qwerty_candidate, swapped_candidate));
        }

        SUBCASE("identical layout and evaluation are tied") {
            const EvaluatedCandidate first{qwerty, synthetic_evaluation(1.0)};
            const EvaluatedCandidate second{qwerty, synthetic_evaluation(1.0)};
            CHECK_FALSE(rank_before(first, second));
            CHECK_FALSE(rank_before(second, first));
            CHECK(rank_tied(first, second));
        }
    }

    TEST_CASE("rank feasible sorts deterministically and assigns competition ranks with ties") {
        const Layout layout_a = Layout::qwerty();
        const Layout layout_b = swapped_layout(0, 1);
        const Layout layout_c = swapped_layout(0, 2);
        const Layout layout_d = swapped_layout(0, 5);
        REQUIRE(layout_c < layout_a);
        REQUIRE(layout_a < layout_b);

        const EvaluatedCandidate best = make_candidate(layout_a, 0.10);
        const EvaluatedCandidate tied_c = make_candidate(layout_c, 0.20);
        const EvaluatedCandidate tied_b = make_candidate(layout_b, 0.20);
        const EvaluatedCandidate duplicate_b = make_candidate(layout_b, 0.20);
        const EvaluatedCandidate worst = make_candidate(layout_d, 0.30);
        const EvaluatedCandidate infeasible = make_candidate(layout_d, 0.05, false);

        const std::vector<EvaluatedCandidate> input{worst, tied_b, infeasible, best, duplicate_b, tied_c};
        const auto ranked = rank_feasible(input);
        REQUIRE_EQ(ranked.size(), 5uz);
        CHECK_EQ(ranked[0].candidate.layout, layout_a);
        CHECK_EQ(ranked[1].candidate.layout, layout_c);
        CHECK_EQ(ranked[2].candidate.layout, layout_b);
        CHECK_EQ(ranked[3].candidate.layout, layout_b);
        CHECK_EQ(ranked[4].candidate.layout, layout_d);
        CHECK_EQ(ranked[0].rank, 1uz);
        CHECK_EQ(ranked[1].rank, 2uz);
        CHECK_EQ(ranked[2].rank, 3uz);
        CHECK_EQ(ranked[3].rank, 3uz);
        CHECK_EQ(ranked[4].rank, 5uz);

        const std::vector<EvaluatedCandidate> reversed{input.rbegin(), input.rend()};
        const std::vector<EvaluatedCandidate> shuffled{tied_c, duplicate_b, worst, best, infeasible, tied_b};
        CHECK_EQ(rank_feasible(reversed), ranked);
        CHECK_EQ(rank_feasible(shuffled), ranked);
        CHECK(rank_feasible({}).empty());
        CHECK(rank_feasible({infeasible}).empty());
    }

    TEST_CASE("feasible QWERTY baseline receives a rank under the same comparison") {
        const Problem problem = evaluation_problem();
        const Calibration calibration = evaluation_calibration(problem);
        const auto baseline = evaluate_baseline(problem, calibration);
        REQUIRE(baseline.has_value());
        CHECK_EQ(baseline->layout, Layout::qwerty());
        const auto qwerty_evaluation = evaluate(problem, calibration, Layout::qwerty());
        REQUIRE(qwerty_evaluation.has_value());
        CHECK_EQ(baseline->evaluation, *qwerty_evaluation);
        CHECK_FALSE(baseline->rank.has_value());
        CHECK(baseline->evaluation.feasible);

        const EvaluatedCandidate better = make_candidate(swapped_layout(0, 1), 0.5);
        const EvaluatedCandidate worse = make_candidate(swapped_layout(0, 2), 0.9);

        BaselineResult middle = *baseline;
        const auto ranked_middle = rank_feasible({worse, better}, &middle);
        REQUIRE_EQ(ranked_middle.size(), 2uz);
        CHECK_EQ(ranked_middle[0].candidate.layout, better.layout);
        CHECK_EQ(ranked_middle[0].rank, 1uz);
        CHECK_EQ(ranked_middle[1].candidate.layout, worse.layout);
        CHECK_EQ(ranked_middle[1].rank, 3uz);
        REQUIRE(middle.rank.has_value());
        CHECK_EQ(*middle.rank, 2uz);

        BaselineResult first = *baseline;
        const EvaluatedCandidate later_a = make_candidate(swapped_layout(0, 3), 0.8);
        const EvaluatedCandidate later_b = make_candidate(swapped_layout(0, 4), 0.9);
        const auto ranked_first = rank_feasible({later_b, later_a}, &first);
        REQUIRE(first.rank.has_value());
        CHECK_EQ(*first.rank, 1uz);
        REQUIRE_EQ(ranked_first.size(), 2uz);
        CHECK_EQ(ranked_first[0].candidate.layout, later_a.layout);
        CHECK_EQ(ranked_first[0].rank, 2uz);
        CHECK_EQ(ranked_first[1].rank, 3uz);
    }

    TEST_CASE("an infeasible QWERTY baseline keeps its full evaluation but has no rank") {
        ConfigDraft config = evaluation_config();
        config.limits.finger_use_limits[std::to_underlying(Finger::RightMiddle)] = 0.5;
        const auto problem = build_problem(evaluation_features(), config);
        REQUIRE(problem.has_value());
        const auto baseline = evaluate_baseline(*problem, evaluation_calibration(*problem));
        REQUIRE(baseline.has_value());
        CHECK_EQ(baseline->layout, Layout::qwerty());
        CHECK_FALSE(baseline->evaluation.feasible);
        CHECK_GT(baseline->evaluation.violation_count, 0uz);
        CHECK_FALSE(baseline->rank.has_value());
        CHECK_EQ(baseline->evaluation.raw_costs[0].key_cost, doctest::Approx(3.0));
        CHECK_EQ(baseline->evaluation.raw_costs[0].dis_cost, doctest::Approx(1.0));
        CHECK_EQ(baseline->evaluation.raw_costs[0].seq_cost, doctest::Approx(4.0));
        CHECK_EQ(baseline->evaluation.raw_costs[1].key_cost, doctest::Approx(3.0));
        CHECK_EQ(baseline->evaluation.raw_costs[1].dis_cost, doctest::Approx(1.0));
        CHECK_EQ(baseline->evaluation.raw_costs[1].seq_cost, doctest::Approx(3.0));
        CHECK_EQ(baseline->evaluation.normalized[0].normalized, doctest::Approx(0.5));
        CHECK_EQ(baseline->evaluation.contributions[0], doctest::Approx(0.25));
        CHECK_EQ(baseline->evaluation.total_score, doctest::Approx(0.7375));
        CHECK(baseline->evaluation.vetoes[0].violations.empty());
        CHECK_EQ(baseline->evaluation.vetoes[1].violation_count(), 1uz);
        CHECK_EQ(baseline->evaluation.vetoes[1].violations.front().rule, VetoRule::FingerUsage);

        BaselineResult ranked_bad = *baseline;
        const EvaluatedCandidate better = make_candidate(swapped_layout(0, 1), 0.5);
        const EvaluatedCandidate worse = make_candidate(swapped_layout(0, 2), 0.9);
        const auto ranked = rank_feasible({worse, better}, &ranked_bad);
        CHECK_FALSE(ranked_bad.rank.has_value());
        REQUIRE_EQ(ranked.size(), 2uz);
        CHECK_EQ(ranked[0].candidate.layout, better.layout);
        CHECK_EQ(ranked[0].rank, 1uz);
        CHECK_EQ(ranked[1].candidate.layout, worse.layout);
        CHECK_EQ(ranked[1].rank, 2uz);
    }

    TEST_CASE("evaluate_baseline propagates evaluation errors without a partial baseline") {
        const Problem problem = evaluation_problem();
        ConfigDraft other_config = evaluation_config();
        other_config.metric.key_costs[10] += 0.5;
        const auto other_problem = build_problem(evaluation_features(), other_config);
        REQUIRE(other_problem.has_value());
        const auto result = evaluate_baseline(problem, evaluation_calibration(*other_problem));
        REQUIRE_FALSE(result.has_value());
        CHECK_EQ(result.error().category, CoreErrorCategory::CalibrationMismatch);
        CHECK_EQ(result.error().code, CoreErrorCode::CalibrationDomainMismatch);
    }

}
