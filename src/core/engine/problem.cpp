#include "core/problem.hpp"

#include <array>
#include <bit>
#include <cstdint>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "core/calibration.hpp"
#include "core/digest.hpp"

namespace clubmoss {

namespace {

class CanonicalWriter {
public:
    auto u8(const std::uint8_t value) -> void {
        bytes_.push_back(value);
    }

    auto u32(const std::uint32_t value) -> void {
        for (uz shift = 0; shift < 32; shift += 8) {
            bytes_.push_back(static_cast<std::uint8_t>(value >> shift));
        }
    }

    auto u64(const std::uint64_t value) -> void {
        for (uz shift = 0; shift < 64; shift += 8) {
            bytes_.push_back(static_cast<std::uint8_t>(value >> shift));
        }
    }

    auto text(const std::string_view value) -> void {
        u64(value.size());
        for (const char character : value) {
            bytes_.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(character)));
        }
    }

    auto number(const fp value) -> void {
        const fp canonical = value == 0.0 ? 0.0 : value;
        u64(std::bit_cast<std::uint64_t>(canonical));
    }

    auto data() const noexcept -> std::span<const std::uint8_t> {
        return bytes_;
    }

private:
    std::vector<std::uint8_t> bytes_;
};

auto encode_layout(CanonicalWriter& writer, const LayoutPlan& layout) -> void {
    writer.text("layout");
    writer.u64(layout.fixed_keys().size());
    for (const Key& key : layout.fixed_keys()) {
        writer.u8(static_cast<std::uint8_t>(key.pos.index()));
        writer.u8(static_cast<std::uint8_t>(key.val.raw()));
    }
    writer.u64(layout.zones().size());
    for (const Zone& zone : layout.zones()) {
        writer.u64(zone.positions.size());
        for (const KeyPos position : zone.positions) {
            writer.u8(static_cast<std::uint8_t>(position.index()));
        }
        writer.u64(zone.values.size());
        for (const KeyVal value : zone.values) {
            writer.u8(static_cast<std::uint8_t>(value.raw()));
        }
    }
}

auto encode_profile(CanonicalWriter& writer, const CorpusProfile& profile) -> void {
    writer.u8(static_cast<std::uint8_t>(profile.language()));

    writer.text("char");
    writer.u64(profile.char_totals().total_occurrences);
    writer.u64(profile.char_totals().retained_occurrences);
    writer.u64(profile.char_table().size());
    for (const CharFreqEntry& entry : profile.char_table()) {
        writer.u64(entry.count);
        writer.u8(static_cast<std::uint8_t>(entry.key.raw()));
    }

    writer.text("pair");
    writer.u64(profile.pair_totals().total_occurrences);
    writer.u64(profile.pair_totals().retained_occurrences);
    writer.u64(profile.pair_table().size());
    for (const PairFreqEntry& entry : profile.pair_table()) {
        writer.u64(entry.count);
        writer.u8(static_cast<std::uint8_t>(entry.keys[0].raw()));
        writer.u8(static_cast<std::uint8_t>(entry.keys[1].raw()));
    }

    writer.text("bigram");
    writer.u64(profile.bigram_totals().total_occurrences);
    writer.u64(profile.bigram_totals().retained_occurrences);
    writer.u64(profile.bigram_table().size());
    for (const NgramFreqEntry<2>& entry : profile.bigram_table()) {
        writer.u64(entry.count);
        for (const KeyVal value : entry.keys) {
            writer.u8(static_cast<std::uint8_t>(value.raw()));
        }
    }

    writer.text("trigram");
    writer.u64(profile.trigram_totals().total_occurrences);
    writer.u64(profile.trigram_totals().retained_occurrences);
    writer.u64(profile.trigram_table().size());
    for (const NgramFreqEntry<3>& entry : profile.trigram_table()) {
        writer.u64(entry.count);
        for (const KeyVal value : entry.keys) {
            writer.u8(static_cast<std::uint8_t>(value.raw()));
        }
    }
}

auto encode_metric(CanonicalWriter& writer, const MetricParameters& metric) -> void {
    const auto& key_costs = metric.key_costs();
    const auto& coordinates = metric.coordinates();
    const auto& fingers = metric.fingers();
    const auto& finger_bases = metric.finger_bases();
    const auto& pain_levels = metric.pain_levels();
    const auto& pain_costs = metric.pain_costs();
    writer.text("metric");

    writer.text("key_costs");
    for (const fp value : key_costs) {
        writer.number(value);
    }

    writer.text("coordinates");
    for (const Coordinate& coordinate : coordinates) {
        writer.number(coordinate.x);
        writer.number(coordinate.y);
    }

    writer.text("fingers");
    for (const Finger finger : fingers) {
        writer.u8(static_cast<std::uint8_t>(std::to_underlying(finger)));
    }

    writer.text("finger_bases");
    for (const Coordinate& coordinate : finger_bases) {
        writer.number(coordinate.x);
        writer.number(coordinate.y);
    }

    writer.text("pain_levels");
    for (uz a = 0; a < KEY_COUNT; ++a) {
        for (uz b = 0; b < KEY_COUNT; ++b) {
            writer.u8(static_cast<std::uint8_t>(std::to_underlying(pain_levels[a][b])));
        }
    }

    writer.text("pain_costs");
    for (const fp value : pain_costs) {
        writer.number(value);
    }
}

auto encode_policy(CanonicalWriter& writer, const CalibrationPolicy& policy) -> void {
    writer.text("policy");
    writer.u32(policy.algorithm_version);
    writer.u32(policy.numeric_policy_version);
    writer.u64(policy.seed);
    writer.u64(policy.evaluation_budget);
}

} // anonymous namespace

auto compute_calibration_domain_id(
    const LayoutPlan& layout,
    const BilingualCorpus& corpus,
    const MetricParameters& metric,
    const CalibrationPolicy& policy
) -> CalibrationDomainId {
    CanonicalWriter writer;
    writer.text("clubmoss.calibration-domain");
    writer.u32(1);
    encode_layout(writer, layout);
    writer.text("corpus");
    encode_profile(writer, corpus.chinese());
    encode_profile(writer, corpus.english());
    encode_metric(writer, metric);
    encode_policy(writer, policy);
    return CalibrationDomainId{.value = sha256(writer.data())};
}

Problem::Problem(
    Config config,
    BilingualCorpus corpus,
    MetricTables tables,
    CalibrationDomainId calibration_domain_id
) noexcept
    : config_{std::move(config)},
      corpus_{std::move(corpus)},
      tables_{std::move(tables)},
      calibration_domain_id_{calibration_domain_id} {}

auto Problem::build(const BilingualFeatures& features, const ConfigDraft& config_draft)
    -> std::expected<Problem, CoreError> {
    auto chinese = CorpusProfile::build(Language::Chinese, features.chinese);
    if (not chinese.has_value()) {
        return std::unexpected(std::move(chinese.error()));
    }
    auto english = CorpusProfile::build(Language::English, features.english);
    if (not english.has_value()) {
        return std::unexpected(std::move(english.error()));
    }
    auto config = build_config(config_draft);
    if (not config.has_value()) {
        return std::unexpected(std::move(config.error()));
    }

    const Layout qwerty = Layout::qwerty();
    if (const auto violation = config->layout().check(qwerty); violation.has_value()) {
        ErrorContext context{.field_path = "baseline.qwerty"};
        context.zone_index = violation->zone_index;
        context.position = violation->position;
        context.value = violation->value;
        return std::unexpected(CoreError{
            .category = CoreErrorCategory::InvalidBaseline,
            .code = CoreErrorCode::BaselineRejected,
            .context = std::move(context),
        });
    }

    auto corpus = BilingualCorpus::from_profiles(std::move(*chinese), std::move(*english));
    if (not corpus.has_value()) {
        return std::unexpected(std::move(corpus.error()));
    }
    MetricTables tables = MetricTables::from_metric(config->metric());
    CalibrationDomainId domain_id = compute_calibration_domain_id(
        config->layout(),
        *corpus,
        config->metric(),
        CALIBRATION_POLICY
    );
    return Problem{
        std::move(*config),
        std::move(*corpus),
        std::move(tables),
        domain_id,
    };
}

auto build_problem(const BilingualFeatures& features, const ConfigDraft& config)
    -> std::expected<Problem, CoreError> {
    return Problem::build(features, config);
}

} // namespace clubmoss
