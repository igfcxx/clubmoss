#include "core/config.hpp"

#include <array>
#include <cmath>
#include <string>
#include <string_view>
#include <utility>

namespace clubmoss {

namespace {

auto config_error(const CoreErrorCode code, std::string field_path) -> CoreError {
    return CoreError{
        .category = CoreErrorCategory::InvalidConfig,
        .code = code,
        .context = ErrorContext{.field_path = std::move(field_path)},
    };
}

auto checked_non_negative(const fp value, const std::string_view path) -> std::optional<CoreError> {
    if (not std::isfinite(value)) {
        return config_error(CoreErrorCode::NotFinite, std::string{path});
    }
    if (value < 0.0) {
        return config_error(CoreErrorCode::OutOfRange, std::string{path});
    }
    return std::nullopt;
}

} // anonymous namespace

auto MetricParameters::build(const MetricDraft& draft) -> std::expected<MetricParameters, CoreError> {
    MetricParameters metric;
    for (uz i = 0; i < KEY_COUNT; ++i) {
        const std::string path = "metric.key_costs[" + std::to_string(i) + "]";
        if (const auto error = checked_non_negative(draft.key_costs[i], path); error.has_value()) {
            return std::unexpected(*error);
        }
        metric.key_costs_[i] = draft.key_costs[i];
    }
    for (uz i = 0; i < KEY_COUNT; ++i) {
        for (uz axis = 0; axis < 2; ++axis) {
            const fp value = draft.coordinates[i][axis];
            if (not std::isfinite(value)) {
                return std::unexpected(config_error(
                    CoreErrorCode::NotFinite,
                    "metric.coordinates[" + std::to_string(i) + "]." + (axis == 0 ? "x" : "y")
                ));
            }
            if (axis == 0) {
                metric.coordinates_[i].x = value;
            } else {
                metric.coordinates_[i].y = value;
            }
        }
    }
    for (uz i = 0; i < KEY_COUNT; ++i) {
        const std::int64_t raw = draft.fingers[i];
        if (raw < 0 or raw >= static_cast<std::int64_t>(FINGER_COUNT)) {
            return std::unexpected(config_error(
                CoreErrorCode::OutOfRange,
                "metric.fingers[" + std::to_string(i) + "]"
            ));
        }
        metric.fingers_[i] = static_cast<Finger>(static_cast<uz>(raw));
    }
    for (uz f = 0; f < FINGER_COUNT; ++f) {
        for (uz axis = 0; axis < 2; ++axis) {
            const fp value = draft.finger_bases[f][axis];
            if (not std::isfinite(value)) {
                return std::unexpected(config_error(
                    CoreErrorCode::NotFinite,
                    "metric.finger_bases[" + std::to_string(f) + "]." + (axis == 0 ? "x" : "y")
                ));
            }
            if (axis == 0) {
                metric.finger_bases_[f].x = value;
            } else {
                metric.finger_bases_[f].y = value;
            }
        }
    }
    for (uz a = 0; a < KEY_COUNT; ++a) {
        for (uz b = 0; b < KEY_COUNT; ++b) {
            const std::int64_t raw = draft.pain_levels[a][b];
            if (raw < 0 or raw >= static_cast<std::int64_t>(PAIN_LEVEL_COUNT)) {
                return std::unexpected(config_error(
                    CoreErrorCode::OutOfRange,
                    "metric.pain_levels[" + std::to_string(a) + "][" + std::to_string(b) + "]"
                ));
            }
            metric.pain_levels_[a][b] = static_cast<PainLevel>(static_cast<uz>(raw));
        }
    }
    for (uz level = 0; level < PAIN_LEVEL_COUNT; ++level) {
        const std::string path = "metric.pain_costs[" + std::to_string(level) + "]";
        if (const auto error = checked_non_negative(draft.pain_costs[level], path); error.has_value()) {
            return std::unexpected(*error);
        }
        metric.pain_costs_[level] = draft.pain_costs[level];
    }
    return metric;
}

auto VetoLimits::build(const VetoLimitsDraft& draft) -> std::expected<VetoLimits, CoreError> {
    VetoLimits limits;
    for (uz f = 0; f < FINGER_COUNT; ++f) {
        const std::string path = "limits.finger_use_limits[" + std::to_string(f) + "]";
        if (const auto error = checked_non_negative(draft.finger_use_limits[f], path); error.has_value()) {
            return std::unexpected(*error);
        }
        limits.finger_use_limits_[f] = draft.finger_use_limits[f];
    }
    for (uz f = 0; f < FINGER_COUNT; ++f) {
        const std::string path = "limits.finger_mov_limits[" + std::to_string(f) + "]";
        if (const auto error = checked_non_negative(draft.finger_mov_limits[f], path); error.has_value()) {
            return std::unexpected(*error);
        }
        limits.finger_mov_limits_[f] = draft.finger_mov_limits[f];
    }
    if (const auto error = checked_non_negative(
            draft.hand_use_imbalance_limit,
            "limits.hand_use_imbalance_limit"
        );
        error.has_value()) {
        return std::unexpected(*error);
    }
    if (const auto error = checked_non_negative(
            draft.hand_mov_imbalance_limit,
            "limits.hand_mov_imbalance_limit"
        );
        error.has_value()) {
        return std::unexpected(*error);
    }
    limits.hand_use_imbalance_limit_ = draft.hand_use_imbalance_limit;
    limits.hand_mov_imbalance_limit_ = draft.hand_mov_imbalance_limit;
    if (draft.allowed_pain_level < 0 or draft.allowed_pain_level >= static_cast<std::int64_t>(PAIN_LEVEL_COUNT)) {
        return std::unexpected(config_error(CoreErrorCode::OutOfRange, "limits.allowed_pain_level"));
    }
    limits.allowed_pain_level_ = static_cast<PainLevel>(static_cast<uz>(draft.allowed_pain_level));
    if (draft.top_k_ngrams < 1) {
        return std::unexpected(config_error(CoreErrorCode::OutOfRange, "limits.top_k_ngrams"));
    }
    limits.top_k_ngrams_ = static_cast<uz>(draft.top_k_ngrams);
    return limits;
}

auto MetricWeights::build(const MetricWeightsDraft& draft) -> std::expected<MetricWeights, CoreError> {
    MetricWeights weights;
    constexpr std::array<std::string_view, LANGUAGE_COUNT> language_names{"chinese", "english"};
    constexpr std::array<std::string_view, METRIC_COUNT> metric_names{"key_cost", "dis_cost", "seq_cost"};
    for (uz language = 0; language < LANGUAGE_COUNT; ++language) {
        for (uz metric = 0; metric < METRIC_COUNT; ++metric) {
            const std::string path = "weights." + std::string{language_names[language]} + "."
                                     + std::string{metric_names[metric]};
            const fp value = draft.weights[language][metric];
            if (const auto error = checked_non_negative(value, path); error.has_value()) {
                return std::unexpected(*error);
            }
            weights.weights_[language][metric] = value;
        }
    }
    return weights;
}

auto EngineConfig::build(const EngineConfigDraft& draft) -> std::expected<EngineConfig, CoreError> {
    if (draft.population_size < 1) {
        return std::unexpected(config_error(CoreErrorCode::OutOfRange, "engine.population_size"));
    }
    if (draft.max_epochs < 0) {
        return std::unexpected(config_error(CoreErrorCode::OutOfRange, "engine.max_epochs"));
    }
    if (draft.epoch_stagnation_limit < 1) {
        return std::unexpected(config_error(CoreErrorCode::OutOfRange, "engine.epoch_stagnation_limit"));
    }
    if (draft.max_restarts < 0) {
        return std::unexpected(config_error(CoreErrorCode::OutOfRange, "engine.max_restarts"));
    }
    EngineConfig engine;
    engine.population_size_ = static_cast<uz>(draft.population_size);
    engine.max_epochs_ = static_cast<uz>(draft.max_epochs);
    engine.epoch_stagnation_limit_ = static_cast<uz>(draft.epoch_stagnation_limit);
    engine.max_restarts_ = static_cast<uz>(draft.max_restarts);
    return engine;
}

Config::Config(
    LayoutPlan layout,
    MetricParameters metric,
    VetoLimits limits,
    MetricWeights weights,
    EngineConfig engine
) noexcept
    : layout_{std::move(layout)},
      metric_{std::move(metric)},
      limits_{std::move(limits)},
      weights_{std::move(weights)},
      engine_{std::move(engine)} {}

auto Config::build(const ConfigDraft& draft) -> std::expected<Config, CoreError> {
    auto layout = LayoutPlan::build(draft.layout);
    if (not layout.has_value()) {
        return std::unexpected(layout.error());
    }
    auto metric = MetricParameters::build(draft.metric);
    if (not metric.has_value()) {
        return std::unexpected(std::move(metric.error()));
    }
    auto limits = VetoLimits::build(draft.limits);
    if (not limits.has_value()) {
        return std::unexpected(std::move(limits.error()));
    }
    auto weights = MetricWeights::build(draft.weights);
    if (not weights.has_value()) {
        return std::unexpected(std::move(weights.error()));
    }
    auto engine = EngineConfig::build(draft.engine);
    if (not engine.has_value()) {
        return std::unexpected(std::move(engine.error()));
    }
    return Config{
        std::move(*layout),
        std::move(*metric),
        std::move(*limits),
        std::move(*weights),
        std::move(*engine),
    };
}

auto build_config(const ConfigDraft& draft) -> std::expected<Config, CoreError> {
    return Config::build(draft);
}

} // namespace clubmoss
