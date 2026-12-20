#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "core/config.hpp"
#include "core/corpus.hpp"
#include "core/layout.hpp"
#include "core/types.hpp"

namespace clubmoss::testing {

inline auto qwerty_layout_draft() -> LayoutDraft {
    LayoutDraft layout;
    layout.fixed_keys = {
        FixedKeyDraft{.pos = 29, .val = "/"},
        FixedKeyDraft{.pos = 19, .val = ";"},
        FixedKeyDraft{.pos = 27, .val = ","},
        FixedKeyDraft{.pos = 28, .val = "."},
    };
    layout.zones = {
        ZoneDraft{
            .positions = {23, 22, 21, 20},
            .values = {"V", "X", "C", "Z"},
        },
        ZoneDraft{
            .positions = {9, 0, 1, 2, 3, 4, 5, 6, 7, 8, 10, 11, 12, 13, 14, 15, 16, 17, 18, 26, 25, 24},
            .values = {
                "P", "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "A", "S", "D", "F", "G", "H",
                "J", "K", "L", "M", "N", "B",
            },
        },
    };
    return layout;
}

inline auto char_counts(std::vector<std::pair<char, std::int64_t>> overrides) -> std::vector<CharCountDraft> {
    std::vector<CharCountDraft> entries;
    for (const KeyVal value : KeyVal::all()) {
        std::int64_t count = 0;
        for (const auto& [key, override_count] : overrides) {
            if (key == value.raw()) {
                count = override_count;
            }
        }
        entries.push_back(CharCountDraft{.key = std::string(1, value.raw()), .count = count});
    }
    return entries;
}

inline auto gram(std::vector<std::string> keys, std::int64_t count) -> GramCountDraft {
    return GramCountDraft{.keys = std::move(keys), .count = count};
}

inline auto valid_chinese_profile() -> ProfileDraft {
    ProfileDraft profile;
    profile.char_counts = CharTableDraft{
        .total_occurrences = 5,
        .retained_occurrences = 5,
        .entries = char_counts({{'N', 1}, {'I', 1}, {'H', 1}, {'A', 1}, {'O', 1}}),
    };
    profile.pair_counts = GramTableDraft{
        .total_occurrences = 5,
        .retained_occurrences = 5,
        .entries = {
            gram({"N", "I"}, 1),
            gram({"I", " "}, 1),
            gram({" ", "H"}, 1),
            gram({"H", "A"}, 1),
            gram({"A", "O"}, 1),
        },
    };
    profile.bigram_counts = GramTableDraft{
        .total_occurrences = 3,
        .retained_occurrences = 3,
        .entries = {
            gram({"N", "I"}, 1),
            gram({"H", "A"}, 1),
            gram({"A", "O"}, 1),
        },
    };
    profile.trigram_counts = GramTableDraft{
        .total_occurrences = 1,
        .retained_occurrences = 1,
        .entries = {gram({"H", "A", "O"}, 1)},
    };
    return profile;
}

inline auto valid_english_profile() -> ProfileDraft {
    ProfileDraft profile;
    profile.char_counts = CharTableDraft{
        .total_occurrences = 5,
        .retained_occurrences = 5,
        .entries = char_counts({{'H', 1}, {'E', 1}, {'L', 2}, {'O', 1}}),
    };
    profile.pair_counts = GramTableDraft{
        .total_occurrences = 4,
        .retained_occurrences = 4,
        .entries = {
            gram({"H", "E"}, 1),
            gram({"E", "L"}, 1),
            gram({"L", "L"}, 1),
            gram({"L", "O"}, 1),
        },
    };
    profile.bigram_counts = GramTableDraft{
        .total_occurrences = 4,
        .retained_occurrences = 4,
        .entries = {
            gram({"H", "E"}, 1),
            gram({"E", "L"}, 1),
            gram({"L", "L"}, 1),
            gram({"L", "O"}, 1),
        },
    };
    profile.trigram_counts = GramTableDraft{
        .total_occurrences = 3,
        .retained_occurrences = 3,
        .entries = {
            gram({"H", "E", "L"}, 1),
            gram({"E", "L", "L"}, 1),
            gram({"L", "L", "O"}, 1),
        },
    };
    return profile;
}

inline auto valid_features() -> BilingualFeatures {
    BilingualFeatures features;
    features.chinese = valid_chinese_profile();
    features.english = valid_english_profile();
    return features;
}

inline auto valid_config_draft() -> ConfigDraft {
    ConfigDraft config;
    config.layout = qwerty_layout_draft();

    config.metric = MetricDraft{};
    config.metric.key_costs = {
        9.0, 5.0, 3.0, 6.0, 7.0, 9.0, 6.0, 3.0, 5.0, 9.0,
        1.0, 0.0, 0.0, 0.0, 5.0, 5.0, 0.0, 0.0, 0.0, 1.0,
        8.0, 8.0, 6.0, 4.0, 9.0, 6.0, 4.0, 6.0, 8.0, 8.0,
    };
    constexpr std::array<std::array<fp, 2>, KEY_COUNT> coordinates{{
        {0.00, 0.00}, {1.00, 0.00}, {2.00, 0.00}, {3.00, 0.00}, {4.00, 0.00},
        {5.00, 0.00}, {6.00, 0.00}, {7.00, 0.00}, {8.00, 0.00}, {9.00, 0.00},
        {0.25, 1.00}, {1.25, 1.00}, {2.25, 1.00}, {3.25, 1.00}, {4.25, 1.00},
        {5.25, 1.00}, {6.25, 1.00}, {7.25, 1.00}, {8.25, 1.00}, {9.25, 1.00},
        {0.75, 2.00}, {1.75, 2.00}, {2.75, 2.00}, {3.75, 2.00}, {4.75, 2.00},
        {5.75, 2.00}, {6.75, 2.00}, {7.75, 2.00}, {8.75, 2.00}, {9.75, 2.00},
    }};
    config.metric.coordinates = coordinates;
    config.metric.fingers = {
        0, 1, 2, 3, 3, 6, 7, 8, 9, 9,
        0, 1, 2, 3, 3, 6, 7, 8, 9, 9,
        0, 1, 2, 3, 3, 6, 7, 8, 9, 9,
    };
    config.metric.finger_bases = {{
        {0.0, 1.0}, {1.0, 1.0}, {2.0, 1.0}, {3.0, 1.0}, {4.0, 2.0},
        {5.0, 2.0}, {6.0, 1.0}, {7.0, 1.0}, {8.0, 1.0}, {9.0, 1.0},
    }};
    config.metric.pain_levels = {};
    config.metric.pain_costs = {0.0, 1.0, 2.0, 4.0, 8.0};

    config.limits = VetoLimitsDraft{};
    config.limits.finger_use_limits = {0.12, 0.16, 0.25, 0.25, 100.0, 100.0, 0.25, 0.25, 0.16, 0.12};
    config.limits.finger_mov_limits = {0.12, 0.16, 0.25, 0.25, 100.0, 100.0, 0.25, 0.25, 0.16, 0.12};
    config.limits.hand_use_imbalance_limit = 0.025;
    config.limits.hand_mov_imbalance_limit = 0.050;
    config.limits.allowed_pain_level = 3;
    config.limits.top_k_ngrams = 10;

    config.weights = MetricWeightsDraft{};
    config.weights.weights = {{{1.0, 1.0, 1.0}, {1.0, 1.0, 1.0}}};

    config.engine = EngineConfigDraft{
        .population_size = 16,
        .max_epochs = 5,
        .epoch_stagnation_limit = 2,
        .max_restarts = 0,
    };
    return config;
}

} // namespace clubmoss::testing
