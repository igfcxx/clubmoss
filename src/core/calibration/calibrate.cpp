#include "core/calibration.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "core/config.hpp"
#include "core/corpus.hpp"
#include "core/errors.hpp"
#include "core/layout.hpp"
#include "core/metric/detail/_raw_cost_compute.hpp"
#include "core/problem.hpp"

namespace clubmoss {

namespace {

constexpr std::uint64_t SPLITMIX_GAMMA = 0x9E3779B97F4A7C15ULL;

auto mix64(std::uint64_t value) noexcept -> std::uint64_t {
    value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
    return value ^ (value >> 31);
}

class SlotRng {
public:
    explicit SlotRng(std::uint64_t seed) noexcept : state_(seed) {}

    auto next() noexcept -> std::uint64_t {
        state_ += SPLITMIX_GAMMA;
        return mix64(state_);
    }

    auto below(uz bound) noexcept -> uz {
        return static_cast<uz>(next() % static_cast<std::uint64_t>(bound));
    }

private:
    std::uint64_t state_;
};

auto slot_seed(MetricSlot slot) noexcept -> std::uint64_t {
    const std::uint64_t index = static_cast<std::uint64_t>(slot.index()) + 1;
    return mix64(CALIBRATION_POLICY.seed ^ (SPLITMIX_GAMMA * index));
}

auto internal_error(CoreErrorCode code, MetricSlot slot) -> CoreError {
    return CoreError{
        .category = CoreErrorCategory::InternalError,
        .code = code,
        .context = ErrorContext{.field_path = "calibration", .slot = slot},
    };
}

auto frequencies_by_ascii(const CorpusProfile& profile) noexcept -> std::array<fp, 128> {
    std::array<fp, 128> frequencies{};
    for (const CharFreqEntry& entry : profile.char_table()) {
        frequencies[static_cast<unsigned char>(entry.key.raw())] = entry.freq;
    }
    return frequencies;
}

struct KeyExtrema {
    fp minimum{};
    fp maximum{};
};

auto key_extremal_layout(
    const LayoutPlan& plan,
    const std::array<fp, 128>& frequencies,
    const MetricParameters& metric,
    bool for_minimum
) -> Layout {
    std::array<KeyVal, KEY_COUNT> values{};
    for (const Key& key : plan.fixed_keys()) {
        values[key.pos.index()] = key.val;
    }

    struct WeightedValue {
        fp frequency{};
        KeyVal value{};
    };
    struct WeightedPosition {
        fp cost{};
        KeyPos pos{};
    };

    for (const Zone& zone : plan.zones()) {
        std::vector<WeightedValue> weighted_values;
        weighted_values.reserve(zone.values.size());
        for (const KeyVal value : zone.values) {
            weighted_values.push_back(WeightedValue{
                .frequency = frequencies[static_cast<unsigned char>(value.raw())],
                .value = value,
            });
        }
        std::ranges::sort(
            weighted_values,
            [](const WeightedValue& left, const WeightedValue& right) {
                if (left.frequency != right.frequency) {
                    return left.frequency < right.frequency;
                }
                return left.value < right.value;
            }
        );

        std::vector<WeightedPosition> weighted_positions;
        weighted_positions.reserve(zone.positions.size());
        for (const KeyPos pos : zone.positions) {
            weighted_positions.push_back(WeightedPosition{
                .cost = metric.key_costs()[pos.index()],
                .pos = pos,
            });
        }
        std::ranges::sort(
            weighted_positions,
            [for_minimum](const WeightedPosition& left, const WeightedPosition& right) {
                if (left.cost != right.cost) {
                    return for_minimum ? left.cost > right.cost : left.cost < right.cost;
                }
                return left.pos < right.pos;
            }
        );

        for (uz index = 0; index < zone.positions.size(); ++index) {
            values[weighted_positions[index].pos.index()] = weighted_values[index].value;
        }
    }
    return *Layout::from_values(values);
}

auto compute_key_extrema(
    const Problem& problem,
    const CorpusProfile& profile,
    MetricSlot slot
) -> std::expected<KeyExtrema, CoreError> {
    const Config& config = problem.config();
    const LayoutPlan& plan = config.layout();
    const MetricParameters& metric = config.metric();
    const std::array<fp, 128> frequencies = frequencies_by_ascii(profile);
    const Layout minimum_layout = key_extremal_layout(
        plan,
        frequencies,
        metric,
        true
    );
    const Layout maximum_layout = key_extremal_layout(
        plan,
        frequencies,
        metric,
        false
    );
    const fp minimum_value = detail::raw_key_cost(metric, profile, minimum_layout);
    const fp maximum_value = detail::raw_key_cost(metric, profile, maximum_layout);
    if (not std::isfinite(minimum_value) or not std::isfinite(maximum_value)) {
        return std::unexpected(internal_error(CoreErrorCode::NotFinite, slot));
    }
    return KeyExtrema{
        .minimum = std::min(minimum_value, maximum_value),
        .maximum = std::max(minimum_value, maximum_value),
    };
}

/// @return The number of legal layouts when it does not exceed `limit`; otherwise `nullopt`.
auto layout_space_size(const LayoutPlan& plan, uz limit) noexcept -> std::optional<uz> {
    uz total = 1;
    for (const Zone& zone : plan.zones()) {
        for (uz factor = 2; factor <= zone.positions.size(); ++factor) {
            if (total > limit / factor) {
                return std::nullopt;
            }
            total *= factor;
        }
    }
    return total;
}

auto random_layout(const LayoutPlan& plan, SlotRng& rng) -> Layout {
    std::array<KeyVal, KEY_COUNT> values{};
    for (const Key& key : plan.fixed_keys()) {
        values[key.pos.index()] = key.val;
    }
    for (const Zone& zone : plan.zones()) {
        std::vector<KeyVal> permutation = zone.values;
        for (uz remaining = permutation.size(); remaining > 1; --remaining) {
            const uz chosen = rng.below(remaining);
            std::swap(permutation[remaining - 1], permutation[chosen]);
        }
        for (uz index = 0; index < zone.positions.size(); ++index) {
            values[zone.positions[index].index()] = permutation[index];
        }
    }
    return *Layout::from_values(values);
}

auto mutate_layout(const Layout& layout, const LayoutPlan& plan, SlotRng& rng) -> Layout {
    const auto& zones = plan.zones();
    std::array<KeyVal, KEY_COUNT> values = layout.values();
    const Zone& zone = zones[rng.below(zones.size())];
    const uz count = zone.positions.size();
    const uz first = rng.below(count);
    uz second = rng.below(count - 1);
    if (second >= first) {
        ++second;
    }
    std::swap(
        values[zone.positions[first].index()],
        values[zone.positions[second].index()]
    );
    return *Layout::from_values(values);
}

struct SearchExtrema {
    fp minimum{};
    fp maximum{};
    uz evaluations{};
    bool exhaustive{};
};

auto compute_searched_extrema(
    const Problem& problem,
    const CorpusProfile& profile,
    MetricSlot slot
) -> std::expected<SearchExtrema, CoreError> {
    const LayoutPlan& plan = problem.config().layout();
    const MetricTables& tables = problem.tables();
    const auto evaluate = [&tables, &profile, &slot](const Layout& layout) noexcept -> fp {
        if (slot.metric == MetricId::DisCost) {
            return detail::raw_dis_cost(tables, profile, layout);
        }
        return detail::raw_seq_cost(tables, profile, layout);
    };

    if (const auto space_size = layout_space_size(plan, CALIBRATION_POLICY.evaluation_budget);
        space_size.has_value()) {
        std::array<KeyVal, KEY_COUNT> values{};
        for (const Key& key : plan.fixed_keys()) {
            values[key.pos.index()] = key.val;
        }
        fp minimum = 0.0;
        fp maximum = 0.0;
        bool initialized = false;
        uz evaluations = 0;
        std::optional<CoreError> failure;

        const auto visit = [&](auto&& self, uz zone_index, std::array<KeyVal, KEY_COUNT>& current) -> void {
            if (failure.has_value()) {
                return;
            }
            if (zone_index == plan.zones().size()) {
                const auto layout = Layout::from_values(current);
                if (not layout.has_value()) {
                    failure = internal_error(CoreErrorCode::InternalInvariantViolation, slot);
                    return;
                }
                const fp value = evaluate(*layout);
                ++evaluations;
                if (not std::isfinite(value)) {
                    failure = internal_error(CoreErrorCode::NotFinite, slot);
                    return;
                }
                if (not initialized) {
                    minimum = value;
                    maximum = value;
                    initialized = true;
                } else {
                    minimum = std::min(minimum, value);
                    maximum = std::max(maximum, value);
                }
                return;
            }
            const Zone& zone = plan.zones()[zone_index];
            std::vector<KeyVal> permutation = zone.values;
            do {
                for (uz index = 0; index < zone.positions.size(); ++index) {
                    current[zone.positions[index].index()] = permutation[index];
                }
                self(self, zone_index + 1, current);
                if (failure.has_value()) {
                    return;
                }
            } while (std::next_permutation(permutation.begin(), permutation.end()));
        };
        visit(visit, 0uz, values);

        if (failure.has_value()) {
            return std::unexpected(*failure);
        }
        if (not initialized or evaluations != *space_size) {
            return std::unexpected(internal_error(CoreErrorCode::InternalInvariantViolation, slot));
        }
        return SearchExtrema{
            .minimum = minimum,
            .maximum = maximum,
            .evaluations = evaluations,
            .exhaustive = true,
        };
    }

    const uz budget = CALIBRATION_POLICY.evaluation_budget;
    if (budget == 0) {
        return std::unexpected(internal_error(CoreErrorCode::CalibrationRangeInvalid, slot));
    }
    SlotRng rng(slot_seed(slot));
    Layout minimum_layout = random_layout(plan, rng);
    Layout maximum_layout = minimum_layout;
    fp minimum = evaluate(minimum_layout);
    if (not std::isfinite(minimum)) {
        return std::unexpected(internal_error(CoreErrorCode::NotFinite, slot));
    }
    fp maximum = minimum;
    uz evaluations = 1;

    for (uz used = 1; used < budget; ++used) {
        const Layout candidate = [&]() -> Layout {
            if (used % 8 == 0) {
                return random_layout(plan, rng);
            }
            const Layout& parent = used % 2 == 1 ? minimum_layout : maximum_layout;
            return mutate_layout(parent, plan, rng);
        }();
        const fp value = evaluate(candidate);
        ++evaluations;
        if (not std::isfinite(value)) {
            return std::unexpected(internal_error(CoreErrorCode::NotFinite, slot));
        }
        if (value < minimum) {
            minimum = value;
            minimum_layout = candidate;
        }
        if (value > maximum) {
            maximum = value;
            maximum_layout = candidate;
        }
    }
    return SearchExtrema{
        .minimum = minimum,
        .maximum = maximum,
        .evaluations = evaluations,
        .exhaustive = false,
    };
}

auto make_range(fp minimum, fp maximum, RangeBasis basis) -> MetricRange {
    return MetricRange{
        .basis = basis,
        .min = minimum,
        .max = maximum,
    };
}

} // anonymous namespace

auto calibrate(const Problem& problem) -> std::expected<Calibration, CoreError> {
    Calibration calibration{
        .domain_id = problem.calibration_domain_id(),
    };
    uz evaluations_used = 0;
    for (uz index = 0; index < METRIC_SLOT_COUNT; ++index) {
        const auto slot = MetricSlot::from_index(index);
        if (not slot.has_value()) {
            return std::unexpected(CoreError{
                .category = CoreErrorCategory::InternalError,
                .code = CoreErrorCode::InternalInvariantViolation,
            });
        }
        const CorpusProfile& profile = problem.corpus().profile(slot->language);
        CalibrationSlot entry{.slot = *slot};
        if (slot->metric == MetricId::KeyCost) {
            const auto extrema = compute_key_extrema(problem, profile, *slot);
            if (not extrema.has_value()) {
                return std::unexpected(extrema.error());
            }
            const RangeBasis basis = extrema->minimum == extrema->maximum
                                         ? RangeBasis::Constant
                                         : RangeBasis::Analytic;
            entry.range = make_range(extrema->minimum, extrema->maximum, basis);
            entry.evaluations_used = 0;
        } else {
            const auto extrema = compute_searched_extrema(problem, profile, *slot);
            if (not extrema.has_value()) {
                return std::unexpected(extrema.error());
            }
            const bool proven_constant = extrema->exhaustive and extrema->minimum == extrema->maximum;
            const RangeBasis basis = proven_constant ? RangeBasis::Constant : RangeBasis::Searched;
            entry.range = make_range(extrema->minimum, extrema->maximum, basis);
            entry.evaluations_used = extrema->evaluations;
        }
        evaluations_used += entry.evaluations_used;
        calibration.slots[index] = entry;
    }
    calibration.evaluations_used = evaluations_used;

    // Sampled point ranges stay `Searched`: only analytic proof or exhaustive enumeration proves constancy.
    for (const CalibrationSlot& entry : calibration.slots) {
        const MetricRange& range = entry.range;
        const bool finite_and_ordered = std::isfinite(range.min) and std::isfinite(range.max)
                                        and range.min <= range.max;
        const bool impossible_constant = range.basis == RangeBasis::Constant and range.min != range.max;
        const bool impossible_analytic = range.basis == RangeBasis::Analytic and range.min == range.max;
        if (not finite_and_ordered or impossible_constant or impossible_analytic) {
            return std::unexpected(internal_error(CoreErrorCode::InternalInvariantViolation, entry.slot));
        }
    }
    return calibration;
}

} // namespace clubmoss
