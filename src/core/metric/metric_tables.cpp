#include "core/config.hpp"

#include <cmath>
#include <utility>

namespace clubmoss {

auto MetricTables::from_metric(const MetricParameters& metric) noexcept -> MetricTables {
    return MetricTables{metric};
}

MetricTables::MetricTables(const MetricParameters& metric) noexcept {
    const auto& coordinates = metric.coordinates();
    const auto& fingers = metric.fingers();
    const auto& finger_bases = metric.finger_bases();
    const auto& pain_levels = metric.pain_levels();
    const auto& pain_costs = metric.pain_costs();
    for (uz a = 0; a < KEY_COUNT; ++a) {
        for (uz b = 0; b < KEY_COUNT; ++b) {
            const fp dx = coordinates[a].x - coordinates[b].x;
            const fp dy = coordinates[a].y - coordinates[b].y;
            distance_[a * KEY_COUNT + b] = std::sqrt(dx * dx + dy * dy);
        }
    }
    for (uz pos = 0; pos < KEY_COUNT; ++pos) {
        const Finger finger = fingers[pos];
        const uz finger_index = std::to_underlying(finger);
        finger_by_pos_[pos] = finger;
        left_hand_by_pos_[pos] = clubmoss::is_left_hand(finger);
        const fp dx = coordinates[pos].x - finger_bases[finger_index].x;
        const fp dy = coordinates[pos].y - finger_bases[finger_index].y;
        base_travel_[pos] = std::sqrt(dx * dx + dy * dy);
    }
    for (uz a = 0; a < KEY_COUNT; ++a) {
        for (uz b = 0; b < KEY_COUNT; ++b) {
            const PainLevel level = pain_levels[a][b];
            const uz index = a * KEY_COUNT + b;
            pair_pain_level_[index] = level;
            pair_pain_cost_[index] = pain_costs[std::to_underlying(level)];
        }
    }
    for (uz level = 0; level < PAIN_LEVEL_COUNT; ++level) {
        pain_costs_[level] = pain_costs[level];
    }
}

auto MetricTables::distance_between(const KeyPos a, const KeyPos b) const noexcept -> fp {
    return distance_[a.index() * KEY_COUNT + b.index()];
}

auto MetricTables::base_travel(const KeyPos pos) const noexcept -> fp {
    return base_travel_[pos.index()];
}

auto MetricTables::finger_at(const KeyPos pos) const noexcept -> Finger {
    return finger_by_pos_[pos.index()];
}

auto MetricTables::is_left_hand(const KeyPos pos) const noexcept -> bool {
    return left_hand_by_pos_[pos.index()];
}

auto MetricTables::pain_level_between(const KeyPos a, const KeyPos b) const noexcept -> PainLevel {
    return pair_pain_level_[a.index() * KEY_COUNT + b.index()];
}

auto MetricTables::pain_cost_between(const KeyPos a, const KeyPos b) const noexcept -> fp {
    return pair_pain_cost_[a.index() * KEY_COUNT + b.index()];
}

auto MetricTables::pain_cost_of(const PainLevel level) const noexcept -> fp {
    return pain_costs_[std::to_underlying(level)];
}

} // namespace clubmoss
