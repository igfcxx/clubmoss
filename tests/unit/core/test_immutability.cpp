#include <doctest.h>

#include <array>
#include <type_traits>
#include <utility>

#include "core/config.hpp"
#include "core/corpus.hpp"
#include "core/layout.hpp"
#include "core/problem.hpp"
#include "core/types.hpp"

namespace {

using namespace clubmoss;

template <typename T>
constexpr bool is_validated_value = not std::is_default_constructible_v<T> and not std::is_aggregate_v<T>;

} // anonymous namespace

TEST_SUITE("validated-model") {

    TEST_CASE("validated values cannot be default constructed or aggregate initialized") {
        static_assert(is_validated_value<Layout>);
        static_assert(is_validated_value<LayoutPlan>);
        static_assert(is_validated_value<CorpusProfile>);
        static_assert(is_validated_value<MetricParameters>);
        static_assert(is_validated_value<VetoLimits>);
        static_assert(is_validated_value<MetricWeights>);
        static_assert(is_validated_value<EngineConfig>);
        static_assert(is_validated_value<Config>);
        static_assert(is_validated_value<BilingualCorpus>);
        static_assert(is_validated_value<MetricTables>);
        static_assert(is_validated_value<Problem>);
        static_assert(not std::is_constructible_v<MetricTables, const MetricParameters&>);
    }

    TEST_CASE("validated values expose their data through read-only accessors") {
        static_assert(std::is_same_v<decltype(std::declval<Config&>().layout()), const LayoutPlan&>);
        static_assert(std::is_same_v<decltype(std::declval<Config&>().metric()), const MetricParameters&>);
        static_assert(std::is_same_v<decltype(std::declval<Config&>().limits()), const VetoLimits&>);
        static_assert(std::is_same_v<decltype(std::declval<Config&>().weights()), const MetricWeights&>);
        static_assert(std::is_same_v<decltype(std::declval<Config&>().engine()), const EngineConfig&>);

        static_assert(std::is_same_v<
                      decltype(std::declval<MetricParameters&>().key_costs()),
                      const std::array<fp, KEY_COUNT>&>);
        static_assert(std::is_same_v<
                      decltype(std::declval<MetricParameters&>().coordinates()),
                      const std::array<Coordinate, KEY_COUNT>&>);
        static_assert(std::is_same_v<
                      decltype(std::declval<MetricParameters&>().fingers()),
                      const std::array<Finger, KEY_COUNT>&>);
        static_assert(std::is_same_v<
                      decltype(std::declval<MetricParameters&>().finger_bases()),
                      const std::array<Coordinate, FINGER_COUNT>&>);
        static_assert(std::is_same_v<
                      decltype(std::declval<MetricParameters&>().pain_levels()),
                      const std::array<std::array<PainLevel, KEY_COUNT>, KEY_COUNT>&>);
        static_assert(std::is_same_v<
                      decltype(std::declval<MetricParameters&>().pain_costs()),
                      const std::array<fp, PAIN_LEVEL_COUNT>&>);

        static_assert(std::is_same_v<
                      decltype(std::declval<VetoLimits&>().finger_use_limits()),
                      const std::array<fp, FINGER_COUNT>&>);
        static_assert(std::is_same_v<
                      decltype(std::declval<VetoLimits&>().finger_mov_limits()),
                      const std::array<fp, FINGER_COUNT>&>);
        static_assert(std::is_same_v<decltype(std::declval<VetoLimits&>().hand_use_imbalance_limit()), fp>);
        static_assert(std::is_same_v<decltype(std::declval<VetoLimits&>().hand_mov_imbalance_limit()), fp>);
        static_assert(std::is_same_v<decltype(std::declval<VetoLimits&>().allowed_pain_level()), PainLevel>);
        static_assert(std::is_same_v<decltype(std::declval<VetoLimits&>().top_k_ngrams()), uz>);

        static_assert(std::is_same_v<
                      decltype(std::declval<MetricWeights&>().at(Language::Chinese, MetricId::KeyCost)),
                      fp>);
        static_assert(std::is_same_v<decltype(std::declval<EngineConfig&>().population_size()), uz>);
        static_assert(std::is_same_v<decltype(std::declval<EngineConfig&>().max_epochs()), uz>);
        static_assert(std::is_same_v<
                      decltype(std::declval<EngineConfig&>().epoch_stagnation_limit()),
                      uz>);
        static_assert(std::is_same_v<decltype(std::declval<EngineConfig&>().max_restarts()), uz>);

        static_assert(std::is_same_v<decltype(std::declval<BilingualCorpus&>().chinese()), const CorpusProfile&>);
        static_assert(std::is_same_v<decltype(std::declval<BilingualCorpus&>().english()), const CorpusProfile&>);
        static_assert(std::is_same_v<
                      decltype(MetricTables::from_metric(std::declval<const MetricParameters&>())),
                      MetricTables>);

        static_assert(std::is_same_v<decltype(std::declval<Problem&>().config()), const Config&>);
        static_assert(std::is_same_v<decltype(std::declval<Problem&>().corpus()), const BilingualCorpus&>);
        static_assert(std::is_same_v<decltype(std::declval<Problem&>().tables()), const MetricTables&>);
        static_assert(std::is_same_v<
                      decltype(std::declval<Problem&>().calibration_domain_id()),
                      const CalibrationDomainId&>);
    }

}
