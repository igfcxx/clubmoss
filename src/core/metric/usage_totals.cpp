#include "core/metric.hpp"

#include <utility>

#include "core/config.hpp"
#include "core/corpus.hpp"
#include "core/metric/detail/_layout_rejection.hpp"

namespace clubmoss {

namespace {

auto add_movement(UsageTotals& totals, Finger finger, bool left, fp travel) noexcept -> void {
    totals.finger_movement[std::to_underlying(finger)] += travel;
    if (left) {
        totals.left_movement += travel;
    } else {
        totals.right_movement += travel;
    }
}

} // anonymous namespace

auto compute_usage_totals(
    const Problem& problem,
    const Layout& layout,
    const Language language
) -> std::expected<UsageTotals, CoreError> {
    if (auto rejection = detail::layout_rejection(problem.config().layout(), layout); rejection.has_value()) {
        return std::unexpected(std::move(*rejection));
    }

    const CorpusProfile& profile = problem.corpus().profile(language);
    const MetricTables& tables = problem.tables();
    UsageTotals totals{};

    for (const CharFreqEntry& entry : profile.char_table()) {
        const KeyPos pos = layout.pos_of(entry.key);
        totals.finger_usage[std::to_underlying(tables.finger_at(pos))] += entry.freq;
    }
    for (uz finger = 0; finger < FINGER_COUNT; ++finger) {
        if (is_left_hand(static_cast<Finger>(finger))) {
            totals.left_usage += totals.finger_usage[finger];
        } else {
            totals.right_usage += totals.finger_usage[finger];
        }
    }

    for (const PairFreqEntry& entry : profile.pair_table()) {
        const bool first_is_space = entry.keys[0].is_space();
        const bool second_is_space = entry.keys[1].is_space();
        if (first_is_space and second_is_space) {
            continue;
        }
        if (first_is_space or second_is_space) {
            const PairSymbol& key_symbol = first_is_space ? entry.keys[1] : entry.keys[0];
            const KeyPos pos = layout.pos_of(*key_symbol.key());
            const fp travel = entry.freq * tables.base_travel(pos);
            add_movement(totals, tables.finger_at(pos), tables.is_left_hand(pos), travel);
            continue;
        }

        const KeyPos first = layout.pos_of(*entry.keys[0].key());
        const KeyPos second = layout.pos_of(*entry.keys[1].key());
        const Finger first_finger = tables.finger_at(first);
        const Finger second_finger = tables.finger_at(second);
        if (first_finger == second_finger) {
            const fp travel = entry.freq * tables.distance_between(first, second);
            add_movement(totals, first_finger, tables.is_left_hand(first), travel);
            continue;
        }

        add_movement(
            totals,
            first_finger,
            tables.is_left_hand(first),
            entry.freq * tables.base_travel(first)
        );
        add_movement(
            totals,
            second_finger,
            tables.is_left_hand(second),
            entry.freq * tables.base_travel(second)
        );
    }
    return totals;
}

} // namespace clubmoss
