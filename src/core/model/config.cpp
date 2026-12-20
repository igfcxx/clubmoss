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

auto build_metric(const MetricDraft& draft) -> std::expected<MetricParameters, CoreError> {
    MetricParameters metric;
    for (uz i = 0; i < KEY_COUNT; ++i) {
        const std::string path = "metric.key_costs[" + std::to_string(i) + "]";
        if (const auto error = checked_non_negative(draft.key_costs[i], path); error.has_value()) {
            return std::unexpected(*error);
        }
        metric.key_costs[i] = draft.key_costs[i];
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
                metric.coordinates[i].x = value;
            } else {
                metric.coordinates[i].y = value;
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
        metric.fingers[i] = static_cast<Finger>(static_cast<uz>(raw));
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
                metric.finger_bases[f].x = value;
            } else {
                metric.finger_bases[f].y = value;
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
            metric.pain_levels[a][b] = static_cast<PainLevel>(static_cast<uz>(raw));
        }
    }
    for (uz level = 0; level < PAIN_LEVEL_COUNT; ++level) {
        const std::string path = "metric.pain_costs[" + std::to_string(level) + "]";
        if (const auto error = checked_non_negative(draft.pain_costs[level], path); error.has_value()) {
            return std::unexpected(*error);
        }
        metric.pain_costs[level] = draft.pain_costs[level];
    }
    return metric;
}

auto build_limits(const VetoLimitsDraft& draft) -> std::expected<VetoLimits, CoreError> {
    VetoLimits limits;
    for (uz f = 0; f < FINGER_COUNT; ++f) {
        const std::string path = "limits.finger_use_limits[" + std::to_string(f) + "]";
        if (const auto error = checked_non_negative(draft.finger_use_limits[f], path); error.has_value()) {
            return std::unexpected(*error);
        }
        limits.finger_use_limits[f] = draft.finger_use_limits[f];
    }
    for (uz f = 0; f < FINGER_COUNT; ++f) {
        const std::string path = "limits.finger_mov_limits[" + std::to_string(f) + "]";
        if (const auto error = checked_non_negative(draft.finger_mov_limits[f], path); error.has_value()) {
            return std::unexpected(*error);
        }
        limits.finger_mov_limits[f] = draft.finger_mov_limits[f];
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
    limits.hand_use_imbalance_limit = draft.hand_use_imbalance_limit;
    limits.hand_mov_imbalance_limit = draft.hand_mov_imbalance_limit;
    if (draft.allowed_pain_level < 0 or draft.allowed_pain_level >= static_cast<std::int64_t>(PAIN_LEVEL_COUNT)) {
        return std::unexpected(config_error(CoreErrorCode::OutOfRange, "limits.allowed_pain_level"));
    }
    limits.allowed_pain_level = static_cast<PainLevel>(static_cast<uz>(draft.allowed_pain_level));
    if (draft.top_k_ngrams < 1) {
        return std::unexpected(config_error(CoreErrorCode::OutOfRange, "limits.top_k_ngrams"));
    }
    limits.top_k_ngrams = static_cast<uz>(draft.top_k_ngrams);
    return limits;
}

auto build_weights(const MetricWeightsDraft& draft) -> std::expected<MetricWeights, CoreError> {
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
            weights.weights[language][metric] = value;
        }
    }
    return weights;
}

auto build_engine(const EngineConfigDraft& draft) -> std::expected<EngineConfig, CoreError> {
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
    return EngineConfig{
        .population_size = static_cast<uz>(draft.population_size),
        .max_epochs = static_cast<uz>(draft.max_epochs),
        .epoch_stagnation_limit = static_cast<uz>(draft.epoch_stagnation_limit),
        .max_restarts = static_cast<uz>(draft.max_restarts),
    };
}

} // anonymous namespace

auto build_config(const ConfigDraft& draft) -> std::expected<Config, CoreError> {
    auto layout = LayoutPlan::build(draft.layout);
    if (not layout.has_value()) {
        return std::unexpected(layout.error());
    }
    auto metric = build_metric(draft.metric);
    if (not metric.has_value()) {
        return std::unexpected(std::move(metric.error()));
    }
    auto limits = build_limits(draft.limits);
    if (not limits.has_value()) {
        return std::unexpected(std::move(limits.error()));
    }
    auto weights = build_weights(draft.weights);
    if (not weights.has_value()) {
        return std::unexpected(std::move(weights.error()));
    }
    auto engine = build_engine(draft.engine);
    if (not engine.has_value()) {
        return std::unexpected(std::move(engine.error()));
    }
    return Config{
        .layout = std::move(*layout),
        .metric = std::move(*metric),
        .limits = std::move(*limits),
        .weights = std::move(*weights),
        .engine = std::move(*engine),
    };
}

} // namespace clubmoss
