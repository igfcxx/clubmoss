#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "_test_evaluation_helpers.hpp"
#include "_test_fixture_helpers.hpp"
#include "core/calibration.hpp"
#include "core/config.hpp"
#include "core/corpus.hpp"
#include "core/evaluation.hpp"
#include "core/layout.hpp"
#include "core/problem.hpp"
#include "core/ranking.hpp"
#include "core/search.hpp"
#include "core/types.hpp"

namespace clubmoss::testing {

/// Builds a layout draft whose mutable zones are the QWERTY keys at `zone_positions`, leaving every
/// other position fixed to its QWERTY value. Every such plan accepts QWERTY by construction.
inline auto qwerty_layout_with_zones(const std::vector<std::vector<uz>>& zone_positions) -> LayoutDraft {
    const Layout qwerty = Layout::qwerty();
    std::array<bool, KEY_COUNT> mutable_positions{};
    for (const std::vector<uz>& positions : zone_positions) {
        for (const uz position : positions) {
            mutable_positions[position] = true;
        }
    }

    const auto key_string = [&qwerty](const uz position) -> std::string {
        return std::string(1, qwerty.val_at(KeyPos::from_index(position)).raw());
    };

    LayoutDraft layout;
    for (uz position = 0; position < KEY_COUNT; ++position) {
        if (not mutable_positions[position]) {
            layout.fixed_keys.push_back(FixedKeyDraft{
                .pos = static_cast<std::int64_t>(position),
                .val = key_string(position),
            });
        }
    }
    for (const std::vector<uz>& positions : zone_positions) {
        ZoneDraft zone;
        for (const uz position : positions) {
            zone.positions.push_back(static_cast<std::int64_t>(position));
            zone.values.push_back(key_string(position));
        }
        layout.zones.push_back(std::move(zone));
    }
    return layout;
}

/// The hand-calculated evaluation fixture restricted to the two A/B placements.
inline auto two_layout_config() -> ConfigDraft {
    ConfigDraft config = evaluation_config();
    config.layout = qwerty_layout_with_zones({{10, 24}});
    return config;
}

/// QWERTY is feasible; placing A on the right index exceeds the tightened finger usage limit.
inline auto mixed_feasibility_config() -> ConfigDraft {
    ConfigDraft config = two_layout_config();
    config.limits.finger_use_limits[static_cast<uz>(Finger::RightIndex)] = 0.5;
    return config;
}

/// Both A/B placements exceed one of the two tightened index-finger usage limits.
inline auto all_infeasible_config() -> ConfigDraft {
    ConfigDraft config = two_layout_config();
    config.limits.finger_use_limits[static_cast<uz>(Finger::LeftIndex)] = 0.5;
    config.limits.finger_use_limits[static_cast<uz>(Finger::RightIndex)] = 0.5;
    return config;
}

/// The hand-calculated fixture with the A/B/C placements as its single mutable zone.
inline auto six_layout_config() -> ConfigDraft {
    ConfigDraft config = evaluation_config();
    config.layout = qwerty_layout_with_zones({{10, 22, 24}});
    config.engine.population_size = 6;
    config.limits.hand_use_imbalance_limit = 1.0;
    config.limits.hand_mov_imbalance_limit = 1.0;
    config.limits.allowed_pain_level = static_cast<std::int64_t>(PainLevel::Extreme);
    return config;
}

/// QWERTY with all thirty keys fixed: the unique legal layout.
inline auto zero_zone_config() -> ConfigDraft {
    ConfigDraft config = evaluation_config();
    config.layout = qwerty_layout_with_zones({});
    return config;
}

/// Limits tight enough that random layouts of the hand-calculated fixture are infeasible, so the
/// flaw penalty has visible selection pressure while report totals stay unchanged.
inline auto penalty_sensitive_config() -> ConfigDraft {
    ConfigDraft config = evaluation_config();
    config.limits.finger_use_limits.fill(0.2);
    config.limits.finger_mov_limits.fill(0.2);
    config.limits.hand_use_imbalance_limit = 0.2;
    config.limits.hand_mov_imbalance_limit = 0.1;
    config.limits.allowed_pain_level = 1;
    return config;
}

/// Bilingual features whose ten top-row keys all have distinct character counts. The gram tables
/// stay from the valid fixture and only refer to keys whose values are unchanged in number.
inline auto search_features() -> BilingualFeatures {
    BilingualFeatures features = valid_features();
    const std::vector<std::pair<char, std::int64_t>> counts{
        {'Q', 10},
        {'W', 9},
        {'E', 8},
        {'R', 7},
        {'T', 6},
        {'Y', 5},
        {'U', 4},
        {'I', 3},
        {'O', 2},
        {'P', 1},
    };
    features.chinese.char_counts = make_char_table(counts);
    features.english.char_counts = make_char_table(counts);
    return features;
}

/// Twenty fixed home/bottom-row keys plus two five-key top-row zones (5! * 5! = 14,400 layouts).
/// Every veto threshold is wide enough that all legal layouts are feasible.
inline auto two_zone_config() -> ConfigDraft {
    ConfigDraft config = valid_config_draft();
    config.layout = qwerty_layout_with_zones({{0, 1, 2, 3, 4}, {5, 6, 7, 8, 9}});
    config.limits.finger_use_limits.fill(1.0);
    config.limits.finger_mov_limits.fill(1.0);
    config.limits.hand_use_imbalance_limit = 1.0;
    config.limits.hand_mov_imbalance_limit = 1.0;
    config.limits.allowed_pain_level = static_cast<std::int64_t>(PainLevel::Extreme);
    config.limits.top_k_ngrams = 10;
    config.engine = EngineConfigDraft{
        .population_size = 16,
        .max_epochs = 1000,
        .epoch_stagnation_limit = 1000,
        .max_restarts = 0,
    };
    return config;
}

inline auto problem_for(BilingualFeatures features, const ConfigDraft& config) -> Problem {
    auto problem = build_problem(features, config);
    REQUIRE(problem.has_value());
    return std::move(*problem);
}

inline auto enumerate_layouts(const LayoutPlan& plan) -> std::vector<Layout> {
    std::vector<Layout> layouts;
    std::array<KeyVal, KEY_COUNT> base{};
    for (const Key& key : plan.fixed_keys()) {
        base[key.pos.index()] = key.val;
    }

    const auto place = [&](this auto&& self, const uz zone_index) -> void {
        if (zone_index == plan.zones().size()) {
            layouts.push_back(*Layout::from_values(base));
            return;
        }
        const Zone& zone = plan.zones()[zone_index];
        std::vector<KeyVal> permutation = zone.values;
        do {
            for (uz index = 0; index < zone.positions.size(); ++index) {
                base[zone.positions[index].index()] = permutation[index];
            }
            self(zone_index + 1);
        } while (std::next_permutation(permutation.begin(), permutation.end()));
    };
    place(0);
    return layouts;
}

inline auto evaluate_all_layouts(const Problem& problem, const Calibration& calibration)
    -> std::vector<EvaluatedCandidate> {
    std::vector<EvaluatedCandidate> candidates;
    for (const Layout& layout : enumerate_layouts(problem.config().layout())) {
        auto evaluation = evaluate(problem, calibration, layout);
        REQUIRE(evaluation.has_value());
        candidates.push_back(EvaluatedCandidate{
            .layout = layout,
            .evaluation = std::move(*evaluation),
        });
    }
    return candidates;
}

inline auto ranked_feasible(std::vector<EvaluatedCandidate> candidates, const uz limit)
    -> std::vector<EvaluatedCandidate> {
    std::erase_if(candidates, [](const EvaluatedCandidate& candidate) {
        return not candidate.evaluation.feasible;
    });
    std::ranges::sort(candidates, [](const EvaluatedCandidate& left, const EvaluatedCandidate& right) {
        return rank_before(left, right);
    });
    if (candidates.size() > limit) {
        candidates.erase(
            candidates.begin() + static_cast<std::ptrdiff_t>(limit),
            candidates.end()
        );
    }
    return candidates;
}

inline auto expected_top_k(const SearchOutcome& outcome, const uz top_k) -> std::vector<EvaluatedCandidate> {
    return ranked_feasible(outcome.archive, top_k);
}

inline auto search_loss_of(const EvaluatedCandidate& candidate, const fp penalty) -> fp {
    return candidate.evaluation.total_score + penalty * static_cast<fp>(candidate.evaluation.violation_count);
}

inline auto expected_best_loss(const std::vector<EvaluatedCandidate>& candidates, const fp penalty) -> fp {
    fp best = search_loss_of(candidates.front(), penalty);
    for (const EvaluatedCandidate& candidate : candidates) {
        const fp loss = search_loss_of(candidate, penalty);
        if (loss < best) {
            best = loss;
        }
    }
    return best;
}

inline auto make_search_params(
    const uz budget,
    const uz top_k = 5,
    const std::uint64_t seed = 0,
    const fp penalty = DEFAULT_FLAW_PENALTY
) -> SearchParams {
    return SearchParams{
        .seed = seed,
        .evaluation_budget = budget,
        .top_k = top_k,
        .flaw_penalty = penalty,
        .time_limit_ms = std::nullopt,
    };
}

inline auto require_search(
    const Problem& problem,
    const Calibration& calibration,
    const SearchParams& params,
    const RunHooks& hooks = {}
) -> SearchOutcome {
    auto outcome = search(problem, calibration, params, hooks);
    REQUIRE(outcome.has_value());
    return std::move(*outcome);
}

inline auto check_archive_matches_direct_evaluation(
    const Problem& problem,
    const Calibration& calibration,
    const std::vector<EvaluatedCandidate>& archive
) -> void {
    for (const EvaluatedCandidate& candidate : archive) {
        CHECK(problem.config().layout().accepts(candidate.layout));
        const auto evaluation = evaluate(problem, calibration, candidate.layout);
        REQUIRE(evaluation.has_value());
        CHECK(candidate.evaluation == *evaluation);
    }
}

} // namespace clubmoss::testing
