#pragma once

#include <array>
#include <cstdint>
#include <utility>
#include <vector>

#include "core/calibration.hpp"
#include "core/config.hpp"
#include "core/corpus.hpp"
#include "core/problem.hpp"
#include "core/types.hpp"
#include "_test_fixture_helpers.hpp"

namespace clubmoss::testing {

inline auto make_char_table(std::vector<std::pair<char, std::int64_t>> counts) -> CharTableDraft {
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

inline auto make_gram_table(std::vector<GramCountDraft> entries) -> GramTableDraft {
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

/// Hand-calculated bilingual fixture on the QWERTY positions A=10, B=24, C=22, D=12.
///
/// Chinese: chars A(3), B(1); pairs A-B(3), A-space(2), space-space(3); bigrams A-B(3), B-A(1);
/// trigram A-B-A(1). English: chars C(2), D(2); pairs C-D(1), space-D(1); bigram C-D(1);
/// trigram C-D-C(1). The resulting raw costs are Chinese (3, 1, 4) and English (3, 1, 3).
inline auto evaluation_features() -> BilingualFeatures {
    BilingualFeatures features;

    features.chinese.char_counts = make_char_table({{'A', 3}, {'B', 1}});
    features.chinese.pair_counts = make_gram_table({
        gram({"A", "B"}, 3),
        gram({"A", " "}, 2),
        gram({" ", " "}, 3),
    });
    features.chinese.bigram_counts = make_gram_table({
        gram({"A", "B"}, 3),
        gram({"B", "A"}, 1),
    });
    features.chinese.trigram_counts = make_gram_table({gram({"A", "B", "A"}, 1)});

    features.english.char_counts = make_char_table({{'C', 2}, {'D', 2}});
    features.english.pair_counts = make_gram_table({
        gram({"C", "D"}, 1),
        gram({" ", "D"}, 1),
    });
    features.english.bigram_counts = make_gram_table({gram({"C", "D"}, 1)});
    features.english.trigram_counts = make_gram_table({gram({"C", "D", "C"}, 1)});
    return features;
}

/// Metric geometry for the hand-calculated fixture.
///
/// A=(1,0) belongs to the left index with base (0,0); B=(2,0) belongs to the right index with base
/// (2,1); C=(3,0) and D=(4,0) belong to the right middle finger with base (4,1). All thresholds sit
/// exactly on the fixture's values so the default calibration yields a feasible QWERTY baseline.
inline auto evaluation_config() -> ConfigDraft {
    ConfigDraft config = valid_config_draft();

    config.metric.key_costs.fill(0.0);
    config.metric.key_costs[10] = 4.0;
    config.metric.key_costs[22] = 6.0;

    config.metric.coordinates.fill({0.0, 0.0});
    config.metric.coordinates[10] = {1.0, 0.0};
    config.metric.coordinates[24] = {2.0, 0.0};
    config.metric.coordinates[22] = {3.0, 0.0};
    config.metric.coordinates[12] = {4.0, 0.0};

    config.metric.fingers.fill(0);
    config.metric.fingers[10] = static_cast<std::int64_t>(Finger::LeftIndex);
    config.metric.fingers[24] = static_cast<std::int64_t>(Finger::RightIndex);
    config.metric.fingers[22] = static_cast<std::int64_t>(Finger::RightMiddle);
    config.metric.fingers[12] = static_cast<std::int64_t>(Finger::RightMiddle);

    config.metric.finger_bases.fill({0.0, 0.0});
    config.metric.finger_bases[3] = {0.0, 0.0};
    config.metric.finger_bases[6] = {2.0, 1.0};
    config.metric.finger_bases[7] = {4.0, 1.0};

    config.metric.pain_levels = {};
    config.metric.pain_levels[10][24] = 2;
    config.metric.pain_levels[24][10] = 2;
    config.metric.pain_levels[22][12] = 1;
    config.metric.pain_levels[12][22] = 2;
    config.metric.pain_costs = {0.0, 1.0, 2.0, 4.0, 8.0};

    config.limits.finger_use_limits.fill(1.0);
    config.limits.finger_mov_limits.fill(1.0);
    config.limits.hand_use_imbalance_limit = 0.5;
    config.limits.hand_mov_imbalance_limit = 0.5;
    config.limits.allowed_pain_level = 2;
    config.limits.top_k_ngrams = 10;

    config.weights.weights = {{{0.5, 0.3, 0.2}, {0.25, 0.5, 0.0}}};
    return config;
}

inline auto evaluation_problem() -> Problem {
    auto problem = build_problem(evaluation_features(), evaluation_config());
    REQUIRE(problem.has_value());
    return std::move(*problem);
}

inline auto slot_of(const Language language, const MetricId metric) -> uz {
    return MetricSlot{.language = language, .metric = metric}.index();
}

/// Hand-calculated calibration for the fixture: every raw cost maps to the literal normalized value
/// used by the evaluation tests.
inline auto evaluation_calibration(const Problem& problem) -> Calibration {
    Calibration calibration{.domain_id = problem.calibration_domain_id()};
    const auto set_slot = [&calibration](const uz index, const RangeBasis basis, const fp minimum, const fp maximum) {
        calibration.slots[index] = CalibrationSlot{
            .slot = *MetricSlot::from_index(index),
            .range = MetricRange{.basis = basis, .min = minimum, .max = maximum},
            .evaluations_used = 0,
        };
    };
    set_slot(slot_of(Language::Chinese, MetricId::KeyCost), RangeBasis::Analytic, 0.0, 6.0);
    set_slot(slot_of(Language::Chinese, MetricId::DisCost), RangeBasis::Searched, 0.0, 4.0);
    set_slot(slot_of(Language::Chinese, MetricId::SeqCost), RangeBasis::Searched, 0.0, 8.0);
    set_slot(slot_of(Language::English, MetricId::KeyCost), RangeBasis::Analytic, 0.0, 12.0);
    set_slot(slot_of(Language::English, MetricId::DisCost), RangeBasis::Searched, 0.0, 2.0);
    set_slot(slot_of(Language::English, MetricId::SeqCost), RangeBasis::Searched, 0.0, 6.0);
    return calibration;
}

} // namespace clubmoss::testing
