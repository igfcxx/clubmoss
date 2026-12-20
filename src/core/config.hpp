#pragma once

#include <array>
#include <cstdint>
#include <expected>

#include "core/errors.hpp"
#include "core/layout.hpp"
#include "core/types.hpp"

namespace clubmoss {

struct MetricDraft {
    std::array<fp, KEY_COUNT> key_costs{};
    std::array<std::array<fp, 2>, KEY_COUNT> coordinates{};
    std::array<std::int64_t, KEY_COUNT> fingers{};
    std::array<std::array<fp, 2>, FINGER_COUNT> finger_bases{};
    std::array<std::array<std::int64_t, KEY_COUNT>, KEY_COUNT> pain_levels{};
    std::array<fp, PAIN_LEVEL_COUNT> pain_costs{};
};

struct VetoLimitsDraft {
    std::array<fp, FINGER_COUNT> finger_use_limits{};
    std::array<fp, FINGER_COUNT> finger_mov_limits{};
    fp hand_use_imbalance_limit{};
    fp hand_mov_imbalance_limit{};
    std::int64_t allowed_pain_level{};
    std::int64_t top_k_ngrams{};
};

struct MetricWeightsDraft {
    std::array<std::array<fp, METRIC_COUNT>, LANGUAGE_COUNT> weights{};
};

struct EngineConfigDraft {
    std::int64_t population_size{};
    std::int64_t max_epochs{};
    std::int64_t epoch_stagnation_limit{};
    std::int64_t max_restarts{};
};

struct ConfigDraft {
    LayoutDraft layout{};
    MetricDraft metric{};
    VetoLimitsDraft limits{};
    MetricWeightsDraft weights{};
    EngineConfigDraft engine{};
};

struct MetricParameters {
    std::array<fp, KEY_COUNT> key_costs{};
    std::array<Coordinate, KEY_COUNT> coordinates{};
    std::array<Finger, KEY_COUNT> fingers{};
    std::array<Coordinate, FINGER_COUNT> finger_bases{};
    std::array<std::array<PainLevel, KEY_COUNT>, KEY_COUNT> pain_levels{};
    std::array<fp, PAIN_LEVEL_COUNT> pain_costs{};
};

struct VetoLimits {
    std::array<fp, FINGER_COUNT> finger_use_limits{};
    std::array<fp, FINGER_COUNT> finger_mov_limits{};
    fp hand_use_imbalance_limit{};
    fp hand_mov_imbalance_limit{};
    PainLevel allowed_pain_level{PainLevel::No};
    uz top_k_ngrams{};
};

struct MetricWeights {
    std::array<std::array<fp, METRIC_COUNT>, LANGUAGE_COUNT> weights{};

    [[nodiscard]] constexpr auto at(Language language, MetricId metric) const noexcept -> fp {
        return weights[static_cast<uz>(std::to_underlying(language))][std::to_underlying(metric)];
    }
};

/// Validated `[engine]` settings. All four fields come explicitly from TOML.
struct EngineConfig {
    uz population_size{};
    uz max_epochs{};
    uz epoch_stagnation_limit{};
    uz max_restarts{};
};

struct Config {
    LayoutPlan layout;
    MetricParameters metric;
    VetoLimits limits;
    MetricWeights weights;
    EngineConfig engine;
};

/// Validates layout, metric parameters, limits, weights and engine settings in that order.
[[nodiscard]] auto build_config(const ConfigDraft& draft) -> std::expected<Config, CoreError>;

/// Read-only tables derived once from validated metric parameters.
class MetricTables {
public:
    explicit MetricTables(const MetricParameters& metric) noexcept;

    [[nodiscard]] auto distance_between(KeyPos a, KeyPos b) const noexcept -> fp;
    [[nodiscard]] auto base_travel(KeyPos pos) const noexcept -> fp;
    [[nodiscard]] auto finger_at(KeyPos pos) const noexcept -> Finger;
    [[nodiscard]] auto is_left_hand(KeyPos pos) const noexcept -> bool;
    [[nodiscard]] auto pain_level_between(KeyPos a, KeyPos b) const noexcept -> PainLevel;
    [[nodiscard]] auto pain_cost_between(KeyPos a, KeyPos b) const noexcept -> fp;
    [[nodiscard]] auto pain_cost_of(PainLevel level) const noexcept -> fp;

private:
    std::array<fp, KEY_COUNT * KEY_COUNT> distance_{};
    std::array<fp, KEY_COUNT> base_travel_{};
    std::array<Finger, KEY_COUNT> finger_by_pos_{};
    std::array<bool, KEY_COUNT> left_hand_by_pos_{};
    std::array<PainLevel, KEY_COUNT * KEY_COUNT> pair_pain_level_{};
    std::array<fp, KEY_COUNT * KEY_COUNT> pair_pain_cost_{};
    std::array<fp, PAIN_LEVEL_COUNT> pain_costs_{};
};

} // namespace clubmoss
