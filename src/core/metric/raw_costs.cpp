#include "core/metric.hpp"

#include <algorithm>
#include <utility>

#include "core/config.hpp"
#include "core/corpus.hpp"
#include "core/metric/detail/_raw_cost_compute.hpp"

namespace clubmoss {

namespace detail {

auto raw_key_cost(
    const MetricParameters& metric,
    const CorpusProfile& profile,
    const Layout& layout
) noexcept -> fp {
    fp total = 0.0;
    for (const CharFreqEntry& entry : profile.char_table()) {
        const KeyPos pos = layout.pos_of(entry.key);
        total += entry.freq * metric.key_costs()[pos.index()];
    }
    return total;
}

auto raw_dis_cost(
    const MetricTables& tables,
    const CorpusProfile& profile,
    const Layout& layout
) noexcept -> fp {
    fp total = 0.0;
    for (const PairFreqEntry& entry : profile.pair_table()) {
        const bool first_is_space = entry.keys[0].is_space();
        const bool second_is_space = entry.keys[1].is_space();
        if (first_is_space and second_is_space) {
            continue;
        }
        if (first_is_space or second_is_space) {
            const PairSymbol& key_symbol = first_is_space ? entry.keys[1] : entry.keys[0];
            const KeyPos pos = layout.pos_of(*key_symbol.key());
            total += entry.freq * tables.base_travel(pos);
            continue;
        }

        const KeyPos first = layout.pos_of(*entry.keys[0].key());
        const KeyPos second = layout.pos_of(*entry.keys[1].key());
        if (tables.finger_at(first) == tables.finger_at(second)) {
            total += entry.freq * tables.distance_between(first, second);
        } else {
            total += entry.freq * (tables.base_travel(first) + tables.base_travel(second));
        }
    }
    return total;
}

auto raw_seq_cost(
    const MetricTables& tables,
    const CorpusProfile& profile,
    const Layout& layout
) noexcept -> fp {
    fp total = 0.0;
    for (const NgramFreqEntry<2>& entry : profile.bigram_table()) {
        const KeyPos first = layout.pos_of(entry.keys[0]);
        const KeyPos second = layout.pos_of(entry.keys[1]);
        total += entry.freq * tables.pain_cost_between(first, second);
    }
    for (const NgramFreqEntry<3>& entry : profile.trigram_table()) {
        const KeyPos first = layout.pos_of(entry.keys[0]);
        const KeyPos second = layout.pos_of(entry.keys[1]);
        const KeyPos third = layout.pos_of(entry.keys[2]);
        total += entry.freq * std::max(
            tables.pain_cost_between(first, second),
            tables.pain_cost_between(second, third)
        );
    }
    return total;
}

} // namespace detail

auto compute_raw_costs(
    const Problem& problem,
    const Layout& layout,
    const Language language
) -> std::expected<RawCosts, CoreError> {
    if (const auto violation = problem.config().layout().check(layout); violation.has_value()) {
        return std::unexpected(CoreError{
            .category = CoreErrorCategory::InvalidLayout,
            .code = CoreErrorCode::LayoutNotAccepted,
            .context =
                ErrorContext{
                    .field_path = "layout",
                    .zone_index = violation->zone_index,
                    .position = violation->position,
                    .value = violation->value,
                },
        });
    }

    const Config& config = problem.config();
    const CorpusProfile& profile = problem.corpus().profile(language);
    return RawCosts{
        .key_cost = detail::raw_key_cost(config.metric(), profile, layout),
        .dis_cost = detail::raw_dis_cost(problem.tables(), profile, layout),
        .seq_cost = detail::raw_seq_cost(problem.tables(), profile, layout),
    };
}

} // namespace clubmoss
