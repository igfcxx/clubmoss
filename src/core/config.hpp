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

class MetricParameters {
public:
    MetricParameters(const MetricParameters&) = default;
    MetricParameters(MetricParameters&&) noexcept = default;
    auto operator=(const MetricParameters&) -> MetricParameters& = default;
    auto operator=(MetricParameters&&) noexcept -> MetricParameters& = default;

    [[nodiscard]] static auto build(const MetricDraft& draft) -> std::expected<MetricParameters, CoreError>;

    [[nodiscard]] auto key_costs() const noexcept -> const std::array<fp, KEY_COUNT>& {
        return key_costs_;
    }

    [[nodiscard]] auto coordinates() const noexcept -> const std::array<Coordinate, KEY_COUNT>& {
        return coordinates_;
    }

    [[nodiscard]] auto fingers() const noexcept -> const std::array<Finger, KEY_COUNT>& {
        return fingers_;
    }

    [[nodiscard]] auto finger_bases() const noexcept -> const std::array<Coordinate, FINGER_COUNT>& {
        return finger_bases_;
    }

    [[nodiscard]] auto pain_levels() const noexcept
        -> const std::array<std::array<PainLevel, KEY_COUNT>, KEY_COUNT>& {
        return pain_levels_;
    }

    [[nodiscard]] auto pain_costs() const noexcept -> const std::array<fp, PAIN_LEVEL_COUNT>& {
        return pain_costs_;
    }

private:
    MetricParameters() noexcept = default;

    std::array<fp, KEY_COUNT> key_costs_{};
    std::array<Coordinate, KEY_COUNT> coordinates_{};
    std::array<Finger, KEY_COUNT> fingers_{};
    std::array<Coordinate, FINGER_COUNT> finger_bases_{};
    std::array<std::array<PainLevel, KEY_COUNT>, KEY_COUNT> pain_levels_{};
    std::array<fp, PAIN_LEVEL_COUNT> pain_costs_{};
};

class VetoLimits {
public:
    VetoLimits(const VetoLimits&) = default;
    VetoLimits(VetoLimits&&) noexcept = default;
    auto operator=(const VetoLimits&) -> VetoLimits& = default;
    auto operator=(VetoLimits&&) noexcept -> VetoLimits& = default;

    [[nodiscard]] static auto build(const VetoLimitsDraft& draft) -> std::expected<VetoLimits, CoreError>;

    [[nodiscard]] auto finger_use_limits() const noexcept -> const std::array<fp, FINGER_COUNT>& {
        return finger_use_limits_;
    }

    [[nodiscard]] auto finger_mov_limits() const noexcept -> const std::array<fp, FINGER_COUNT>& {
        return finger_mov_limits_;
    }

    [[nodiscard]] auto hand_use_imbalance_limit() const noexcept -> fp {
        return hand_use_imbalance_limit_;
    }

    [[nodiscard]] auto hand_mov_imbalance_limit() const noexcept -> fp {
        return hand_mov_imbalance_limit_;
    }

    [[nodiscard]] auto allowed_pain_level() const noexcept -> PainLevel {
        return allowed_pain_level_;
    }

    [[nodiscard]] auto top_k_ngrams() const noexcept -> uz {
        return top_k_ngrams_;
    }

private:
    VetoLimits() noexcept = default;

    std::array<fp, FINGER_COUNT> finger_use_limits_{};
    std::array<fp, FINGER_COUNT> finger_mov_limits_{};
    fp hand_use_imbalance_limit_{};
    fp hand_mov_imbalance_limit_{};
    PainLevel allowed_pain_level_{PainLevel::No};
    uz top_k_ngrams_{};
};

class MetricWeights {
public:
    MetricWeights(const MetricWeights&) = default;
    MetricWeights(MetricWeights&&) noexcept = default;
    auto operator=(const MetricWeights&) -> MetricWeights& = default;
    auto operator=(MetricWeights&&) noexcept -> MetricWeights& = default;

    [[nodiscard]] static auto build(const MetricWeightsDraft& draft) -> std::expected<MetricWeights, CoreError>;

    [[nodiscard]] constexpr auto at(Language language, MetricId metric) const noexcept -> fp {
        return weights_[static_cast<uz>(std::to_underlying(language))][std::to_underlying(metric)];
    }

    [[nodiscard]] constexpr auto weights() const noexcept
        -> const std::array<std::array<fp, METRIC_COUNT>, LANGUAGE_COUNT>& {
        return weights_;
    }

private:
    MetricWeights() noexcept = default;

    std::array<std::array<fp, METRIC_COUNT>, LANGUAGE_COUNT> weights_{};
};

/// Validated `[engine]` settings. All four fields come explicitly from TOML.
class EngineConfig {
public:
    EngineConfig(const EngineConfig&) = default;
    EngineConfig(EngineConfig&&) noexcept = default;
    auto operator=(const EngineConfig&) -> EngineConfig& = default;
    auto operator=(EngineConfig&&) noexcept -> EngineConfig& = default;

    [[nodiscard]] static auto build(const EngineConfigDraft& draft) -> std::expected<EngineConfig, CoreError>;

    [[nodiscard]] auto population_size() const noexcept -> uz {
        return population_size_;
    }

    [[nodiscard]] auto max_epochs() const noexcept -> uz {
        return max_epochs_;
    }

    [[nodiscard]] auto epoch_stagnation_limit() const noexcept -> uz {
        return epoch_stagnation_limit_;
    }

    [[nodiscard]] auto max_restarts() const noexcept -> uz {
        return max_restarts_;
    }

private:
    EngineConfig() noexcept = default;

    uz population_size_{};
    uz max_epochs_{};
    uz epoch_stagnation_limit_{};
    uz max_restarts_{};
};

class Config {
public:
    Config(const Config&) = default;
    Config(Config&&) noexcept = default;
    auto operator=(const Config&) -> Config& = default;
    auto operator=(Config&&) noexcept -> Config& = default;

    [[nodiscard]] static auto build(const ConfigDraft& draft) -> std::expected<Config, CoreError>;

    [[nodiscard]] auto layout() const noexcept -> const LayoutPlan& {
        return layout_;
    }

    [[nodiscard]] auto metric() const noexcept -> const MetricParameters& {
        return metric_;
    }

    [[nodiscard]] auto limits() const noexcept -> const VetoLimits& {
        return limits_;
    }

    [[nodiscard]] auto weights() const noexcept -> const MetricWeights& {
        return weights_;
    }

    [[nodiscard]] auto engine() const noexcept -> const EngineConfig& {
        return engine_;
    }

private:
    Config(LayoutPlan layout, MetricParameters metric, VetoLimits limits, MetricWeights weights, EngineConfig engine)
        noexcept;

    LayoutPlan layout_;
    MetricParameters metric_;
    VetoLimits limits_;
    MetricWeights weights_;
    EngineConfig engine_;
};

/// Validates layout, metric parameters, limits, weights and engine settings in that order.
[[nodiscard]] auto build_config(const ConfigDraft& draft) -> std::expected<Config, CoreError>;

/// Read-only tables derived once from validated metric parameters.
class MetricTables {
public:
    MetricTables(const MetricTables&) = default;
    MetricTables(MetricTables&&) noexcept = default;
    auto operator=(const MetricTables&) -> MetricTables& = default;
    auto operator=(MetricTables&&) noexcept -> MetricTables& = default;

    /// Derives the immutable lookup tables from already validated metric parameters.
    [[nodiscard]] static auto from_metric(const MetricParameters& metric) noexcept -> MetricTables;

    [[nodiscard]] auto distance_between(KeyPos a, KeyPos b) const noexcept -> fp;
    [[nodiscard]] auto base_travel(KeyPos pos) const noexcept -> fp;
    [[nodiscard]] auto finger_at(KeyPos pos) const noexcept -> Finger;
    [[nodiscard]] auto is_left_hand(KeyPos pos) const noexcept -> bool;
    [[nodiscard]] auto pain_level_between(KeyPos a, KeyPos b) const noexcept -> PainLevel;
    [[nodiscard]] auto pain_cost_between(KeyPos a, KeyPos b) const noexcept -> fp;
    [[nodiscard]] auto pain_cost_of(PainLevel level) const noexcept -> fp;

private:
    explicit MetricTables(const MetricParameters& metric) noexcept;

    std::array<fp, KEY_COUNT * KEY_COUNT> distance_{};
    std::array<fp, KEY_COUNT> base_travel_{};
    std::array<Finger, KEY_COUNT> finger_by_pos_{};
    std::array<bool, KEY_COUNT> left_hand_by_pos_{};
    std::array<PainLevel, KEY_COUNT * KEY_COUNT> pair_pain_level_{};
    std::array<fp, KEY_COUNT * KEY_COUNT> pair_pain_cost_{};
    std::array<fp, PAIN_LEVEL_COUNT> pain_costs_{};
};

} // namespace clubmoss
