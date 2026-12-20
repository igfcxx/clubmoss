#include "cli/report/report.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "cli/args/args.hpp"
#include "core/calibration.hpp"
#include "core/config.hpp"
#include "core/evaluation.hpp"
#include "core/layout.hpp"
#include "core/ranking.hpp"
#include "core/run.hpp"
#include "core/search.hpp"
#include "core/types.hpp"

namespace clubmoss::cli {

namespace {

auto source_token(const OptionSource source) -> std::string_view {
    return source == OptionSource::CommandLine ? "command-line" : "default";
}

auto stop_reason_token(const StopReason reason) -> std::string_view {
    switch (reason) {
        case StopReason::BudgetExhausted:
            return "budget_exhausted";
        case StopReason::EpochStagnation:
            return "epoch_stagnation";
        case StopReason::RestartStagnation:
            return "restart_stagnation";
        case StopReason::SearchSpaceExhausted:
            return "search_space_exhausted";
        case StopReason::TimeLimitExceeded:
            return "time_limit_exceeded";
        case StopReason::Cancelled:
            return "cancelled";
    }
    return "budget_exhausted";
}

auto basis_token(const RangeBasis basis) -> std::string_view {
    switch (basis) {
        case RangeBasis::Analytic:
            return "analytic";
        case RangeBasis::Searched:
            return "searched";
        case RangeBasis::Constant:
            return "constant";
    }
    return "searched";
}

auto language_token(const Language language) -> std::string_view {
    return language == Language::Chinese ? "chinese" : "english";
}

auto metric_token(const MetricId metric) -> std::string_view {
    switch (metric) {
        case MetricId::KeyCost:
            return "key_cost";
        case MetricId::DisCost:
            return "dis_cost";
        case MetricId::SeqCost:
            return "seq_cost";
    }
    return "key_cost";
}

auto rule_token(const VetoRule rule) -> std::string_view {
    switch (rule) {
        case VetoRule::FingerUsage:
            return "finger_usage";
        case VetoRule::HandUsageImbalance:
            return "hand_usage_imbalance";
        case VetoRule::FingerMovementShare:
            return "finger_movement_share";
        case VetoRule::HandMovementImbalance:
            return "hand_movement_imbalance";
        case VetoRule::NgramPain:
            return "ngram_pain";
    }
    return "finger_usage";
}

auto finger_token(const Finger finger) -> std::string_view {
    switch (finger) {
        case Finger::LeftPinky:
            return "left_pinky";
        case Finger::LeftRing:
            return "left_ring";
        case Finger::LeftMiddle:
            return "left_middle";
        case Finger::LeftIndex:
            return "left_index";
        case Finger::LeftThumb:
            return "left_thumb";
        case Finger::RightThumb:
            return "right_thumb";
        case Finger::RightIndex:
            return "right_index";
        case Finger::RightMiddle:
            return "right_middle";
        case Finger::RightRing:
            return "right_ring";
        case Finger::RightPinky:
            return "right_pinky";
    }
    return "left_pinky";
}

auto quote_toml_string(const std::string_view text) -> std::string {
    std::string result;
    result.reserve(text.size() + 2);
    result.push_back('"');
    for (const char raw_character : text) {
        const auto character = static_cast<unsigned char>(raw_character);
        switch (character) {
            case '"':
                result += "\\\"";
                break;
            case '\\':
                result += "\\\\";
                break;
            case '\b':
                result += "\\b";
                break;
            case '\t':
                result += "\\t";
                break;
            case '\n':
                result += "\\n";
                break;
            case '\f':
                result += "\\f";
                break;
            case '\r':
                result += "\\r";
                break;
            default:
                if (character < 0x20 or character == 0x7F) {
                    char buffer[8]{};
                    std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned int>(character));
                    result += buffer;
                } else {
                    result.push_back(raw_character);
                }
                break;
        }
    }
    result.push_back('"');
    return result;
}

auto format_float(const fp value) -> std::string {
    if (std::isnan(value)) {
        return "nan";
    }
    if (std::isinf(value)) {
        return value < 0.0 ? "-inf" : "inf";
    }
    if (value == 0.0) {
        return "0.0";
    }
    char buffer[64]{};
    const auto [end, error] = std::to_chars(
        buffer,
        buffer + sizeof(buffer),
        value,
        std::chars_format::general,
        std::numeric_limits<fp>::max_digits10
    );
    if (error != std::errc{}) {
        return "0.0";
    }
    std::string text(buffer, end);
    if (text.find_first_of(".eE") == std::string::npos) {
        text += ".0";
    }
    return text;
}

auto append_line(std::string& out, const std::string_view key, const std::string_view value) -> void {
    out += key;
    out += " = ";
    out += value;
    out += "\n";
}

auto append_string(std::string& out, const std::string_view key, const std::string_view value) -> void {
    append_line(out, key, quote_toml_string(value));
}

auto append_float(std::string& out, const std::string_view key, const fp value) -> void {
    append_line(out, key, format_float(value));
}

auto append_uint(std::string& out, const std::string_view key, const std::uint64_t value) -> void {
    append_line(out, key, std::to_string(value));
}

auto append_bool(std::string& out, const std::string_view key, const bool value) -> void {
    append_line(out, key, value ? "true" : "false");
}

/// Writes an array one group of tokens per line. An empty array is written as `key = []`.
auto append_tokens_array(
    std::string& out,
    const std::string_view key,
    const std::span<const std::string> tokens,
    const std::size_t per_line
) -> void {
    if (tokens.empty()) {
        out += key;
        out += " = []\n";
        return;
    }
    out += key;
    out += " = [\n";
    for (std::size_t index = 0; index < tokens.size(); index += per_line) {
        out += "    ";
        const std::size_t end = std::min(tokens.size(), index + per_line);
        for (std::size_t inner = index; inner < end; ++inner) {
            out += tokens[inner];
            if (inner + 1 < tokens.size()) {
                out += ", ";
            }
        }
        out += "\n";
    }
    out += "]\n";
}

auto append_inline_tables(std::string& out, const std::string_view key, const std::span<const std::string> entries)
    -> void {
    if (entries.empty()) {
        out += key;
        out += " = []\n";
        return;
    }
    out += key;
    out += " = [\n";
    for (const std::string& entry : entries) {
        out += "    ";
        out += entry;
        out += ",\n";
    }
    out += "]\n";
}

auto float_tokens(const std::span<const fp> values) -> std::vector<std::string> {
    std::vector<std::string> tokens;
    tokens.reserve(values.size());
    for (const fp value : values) {
        tokens.push_back(format_float(value));
    }
    return tokens;
}

auto int_tokens(const std::span<const std::int64_t> values) -> std::vector<std::string> {
    std::vector<std::string> tokens;
    tokens.reserve(values.size());
    for (const std::int64_t value : values) {
        tokens.push_back(std::to_string(value));
    }
    return tokens;
}

auto string_tokens(const std::span<const std::string_view> values) -> std::vector<std::string> {
    std::vector<std::string> tokens;
    tokens.reserve(values.size());
    for (const std::string_view value : values) {
        tokens.push_back(quote_toml_string(value));
    }
    return tokens;
}

auto layout_tokens(const Layout& layout) -> std::vector<std::string> {
    std::vector<std::string> tokens;
    tokens.reserve(KEY_COUNT);
    const std::array<char, KEY_COUNT> raw = layout.raw_values();
    for (const char value : raw) {
        tokens.push_back(quote_toml_string(std::string(1, value)));
    }
    return tokens;
}

auto veto_entry(const VetoViolation& violation) -> std::string {
    std::string entry = "{ rule = ";
    entry += quote_toml_string(rule_token(violation.rule));
    entry += ", actual = ";
    entry += format_float(violation.actual);
    entry += ", threshold = ";
    entry += format_float(violation.threshold);
    if (violation.finger.has_value()) {
        entry += ", finger = ";
        entry += quote_toml_string(finger_token(*violation.finger));
    }
    if (not violation.keys.empty()) {
        entry += ", keys = [";
        for (std::size_t index = 0; index < violation.keys.size(); ++index) {
            if (index > 0) {
                entry += ", ";
            }
            entry += quote_toml_string(std::string(1, violation.keys[index].raw()));
        }
        entry += "]";
    }
    entry += " }";
    return entry;
}

auto append_evaluation_language(
    std::string& out,
    const std::string_view table_prefix,
    const Language language,
    const Evaluation& evaluation
) -> void {
    out += "[";
    out += table_prefix;
    out += ".";
    out += language_token(language);
    out += "]\n";

    const std::size_t language_index = std::to_underlying(language);
    std::vector<std::string> raw_costs;
    std::vector<std::string> normalized;
    std::vector<std::string> unclamped;
    std::vector<std::string> clamp_counts;
    std::vector<std::string> contributions;
    for (std::size_t metric_index = 0; metric_index < METRIC_COUNT; ++metric_index) {
        const auto metric = static_cast<MetricId>(metric_index);
        const MetricSlot slot{.language = language, .metric = metric};
        const NormalizedValue& value = evaluation.normalized_at(slot);
        raw_costs.push_back(format_float(evaluation.raw_costs[language_index].at(metric)));
        normalized.push_back(format_float(value.normalized));
        unclamped.push_back(format_float(value.unclamped));
        clamp_counts.push_back(std::to_string(value.clamp_count));
        contributions.push_back(format_float(evaluation.contribution_at(slot)));
    }
    append_tokens_array(out, "raw_costs", raw_costs, 3);
    append_tokens_array(out, "normalized", normalized, 3);
    append_tokens_array(out, "unclamped", unclamped, 3);
    append_tokens_array(out, "clamp_counts", clamp_counts, 3);
    append_tokens_array(out, "contributions", contributions, 3);
    append_uint(out, "violation_count", evaluation.vetoes[language_index].violation_count());

    std::vector<std::string> vetoes;
    for (const VetoViolation& violation : evaluation.vetoes[language_index].violations) {
        vetoes.push_back(veto_entry(violation));
    }
    append_inline_tables(out, "vetoes", vetoes);
}

auto append_evaluation_fields(
    std::string& out,
    const Layout& layout,
    const Evaluation& evaluation,
    const std::optional<uz> rank
) -> void {
    const std::vector<std::string> layout_strings = layout_tokens(layout);
    append_tokens_array(out, "layout", layout_strings, 10);
    append_bool(out, "feasible", evaluation.feasible);
    append_float(out, "total_score", evaluation.total_score);
    append_uint(out, "violation_count", evaluation.violation_count);
    if (rank.has_value()) {
        append_uint(out, "rank", *rank);
    }
}

auto append_baseline(std::string& out, const BaselineResult& baseline) -> void {
    out += "[baseline]\n";
    append_evaluation_fields(out, baseline.layout, baseline.evaluation, baseline.rank);
    out += "\n";
    append_evaluation_language(out, "baseline", Language::Chinese, baseline.evaluation);
    out += "\n";
    append_evaluation_language(out, "baseline", Language::English, baseline.evaluation);
    out += "\n";
}

auto append_candidate(std::string& out, const RankedCandidate& candidate) -> void {
    out += "[[candidates]]\n";
    append_evaluation_fields(out, candidate.candidate.layout, candidate.candidate.evaluation, candidate.rank);
    out += "\n";
    append_evaluation_language(out, "candidates", Language::Chinese, candidate.candidate.evaluation);
    out += "\n";
    append_evaluation_language(out, "candidates", Language::English, candidate.candidate.evaluation);
    out += "\n";
}

auto append_config(std::string& out, const Config& config) -> void {
    const LayoutPlan& plan = config.layout();
    out += "[config.layout]\n";
    std::vector<std::string> fixed_keys;
    fixed_keys.reserve(plan.fixed_keys().size());
    for (const Key& key : plan.fixed_keys()) {
        std::string entry = "{ pos = ";
        entry += std::to_string(key.pos.index());
        entry += ", val = ";
        entry += quote_toml_string(std::string(1, key.val.raw()));
        entry += " }";
        fixed_keys.push_back(std::move(entry));
    }
    append_inline_tables(out, "fixed_keys", fixed_keys);

    std::vector<std::string> zones;
    zones.reserve(plan.zones().size());
    for (const Zone& zone : plan.zones()) {
        std::string entry = "{ positions = [";
        for (std::size_t index = 0; index < zone.positions.size(); ++index) {
            if (index > 0) {
                entry += ", ";
            }
            entry += std::to_string(zone.positions[index].index());
        }
        entry += "], values = [";
        for (std::size_t index = 0; index < zone.values.size(); ++index) {
            if (index > 0) {
                entry += ", ";
            }
            entry += quote_toml_string(std::string(1, zone.values[index].raw()));
        }
        entry += "] }";
        zones.push_back(std::move(entry));
    }
    append_inline_tables(out, "mutable_zones", zones);
    out += "\n";

    const MetricParameters& metric = config.metric();
    out += "[config.metric]\n";
    append_tokens_array(out, "key_costs", float_tokens(metric.key_costs()), 10);
    std::vector<std::string> coordinates;
    coordinates.reserve(KEY_COUNT);
    for (const Coordinate& coordinate : metric.coordinates()) {
        coordinates.push_back("[" + format_float(coordinate.x) + ", " + format_float(coordinate.y) + "]");
    }
    append_tokens_array(out, "coordinates", coordinates, 5);
    std::vector<std::string> fingers;
    fingers.reserve(KEY_COUNT);
    for (const Finger finger : metric.fingers()) {
        fingers.push_back(std::to_string(std::to_underlying(finger)));
    }
    append_tokens_array(out, "fingers", fingers, 10);
    std::vector<std::string> finger_bases;
    finger_bases.reserve(FINGER_COUNT);
    for (const Coordinate& base : metric.finger_bases()) {
        finger_bases.push_back("[" + format_float(base.x) + ", " + format_float(base.y) + "]");
    }
    append_tokens_array(out, "finger_bases", finger_bases, 5);
    std::vector<std::string> pain_rows;
    pain_rows.reserve(KEY_COUNT);
    for (const auto& row : metric.pain_levels()) {
        std::string line = "[";
        for (std::size_t column = 0; column < row.size(); ++column) {
            if (column > 0) {
                line += ", ";
            }
            line += std::to_string(std::to_underlying(row[column]));
        }
        line += "]";
        pain_rows.push_back(std::move(line));
    }
    append_tokens_array(out, "pain_levels", pain_rows, 1);
    append_tokens_array(out, "pain_costs", float_tokens(metric.pain_costs()), 5);
    out += "\n";

    const VetoLimits& limits = config.limits();
    out += "[config.limits]\n";
    append_tokens_array(out, "finger_use_limits", float_tokens(limits.finger_use_limits()), 10);
    append_tokens_array(out, "finger_mov_limits", float_tokens(limits.finger_mov_limits()), 10);
    append_float(out, "hand_use_imbalance_limit", limits.hand_use_imbalance_limit());
    append_float(out, "hand_mov_imbalance_limit", limits.hand_mov_imbalance_limit());
    append_uint(out, "allowed_pain_level", std::to_underlying(limits.allowed_pain_level()));
    append_uint(out, "top_k_ngrams", limits.top_k_ngrams());
    out += "\n";

    const MetricWeights& weights = config.weights();
    for (const Language language : {Language::Chinese, Language::English}) {
        out += "[config.weights.";
        out += language_token(language);
        out += "]\n";
        append_float(out, "key_cost", weights.at(language, MetricId::KeyCost));
        append_float(out, "dis_cost", weights.at(language, MetricId::DisCost));
        append_float(out, "seq_cost", weights.at(language, MetricId::SeqCost));
        out += "\n";
    }

    const EngineConfig& engine = config.engine();
    out += "[config.engine]\n";
    append_uint(out, "population_size", engine.population_size());
    append_uint(out, "max_epochs", engine.max_epochs());
    append_uint(out, "epoch_stagnation_limit", engine.epoch_stagnation_limit());
    append_uint(out, "max_restarts", engine.max_restarts());
    out += "\n";
}

auto append_calibration(std::string& out, const Calibration& calibration) -> void {
    out += "[calibration]\n";
    append_uint(out, "algorithm_version", CALIBRATION_ALGORITHM_VERSION);
    append_uint(out, "numeric_policy_version", NUMERIC_POLICY_VERSION);
    append_uint(out, "seed", CALIBRATION_SEED);
    append_uint(out, "evaluation_budget", CALIBRATION_EVALUATION_BUDGET);
    append_uint(out, "evaluations_used", calibration.evaluations_used);
    append_string(out, "domain_id", calibration.domain_id.to_hex());
    out += "\n";
    for (std::size_t index = 0; index < calibration.slots.size(); ++index) {
        const CalibrationSlot& slot = calibration.slots[index];
        out += "[[calibration.slots]]\n";
        append_uint(out, "index", index);
        append_string(out, "language", language_token(slot.slot.language));
        append_string(out, "metric", metric_token(slot.slot.metric));
        append_string(out, "basis", basis_token(slot.range.basis));
        append_float(out, "min", slot.range.min);
        append_float(out, "max", slot.range.max);
        append_uint(out, "evaluations_used", slot.evaluations_used);
        out += "\n";
    }
}

auto append_inputs(std::string& out, const ReportContext& context) -> void {
    out += "[inputs]\n";
    append_string(out, "config_path", context.config_path);
    append_string(out, "config_sha256", context.config_sha256.to_hex());
    append_string(out, "features_path", context.features_path);
    append_string(out, "features_sha256", context.features_sha256.to_hex());
    out += "\n";
}

auto append_search(std::string& out, const SearchParams& params, const SearchOptionSources& sources) -> void {
    out += "[search]\n";
    if (params.seed <= static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
        append_uint(out, "seed", params.seed);
    } else {
        // TOML integers are signed 64-bit; preserve the full uint64 range as a decimal string.
        append_string(out, "seed", std::to_string(params.seed));
    }
    append_string(out, "seed_source", source_token(sources.seed));
    append_uint(out, "evaluation_budget", params.evaluation_budget);
    append_string(out, "evaluation_budget_source", source_token(sources.evaluation_budget));
    append_uint(out, "top_k", params.top_k);
    append_string(out, "top_k_source", source_token(sources.top_k));
    append_float(out, "flaw_penalty", params.flaw_penalty);
    append_string(out, "flaw_penalty_source", source_token(sources.flaw_penalty));
    append_uint(out, "time_limit_ms", params.time_limit_ms.value_or(0));
    append_string(out, "time_limit_ms_source", source_token(sources.time_limit_ms));
    out += "\n";
}

auto append_summary(std::string& out, const RunResult& result) -> void {
    const SearchSummary& search = result.search();
    out += "[summary]\n";
    append_string(out, "stop_reason", stop_reason_token(search.stop_reason));
    append_uint(out, "requested_k", result.params().top_k);
    append_uint(out, "feasible_count", result.ranked_candidates().size());
    append_uint(out, "epochs", search.epochs);
    append_uint(out, "restarts", search.restarts);
    append_uint(out, "archive_inserted_count", search.archive_stats.inserted_count);
    append_uint(out, "archive_duplicate_count", search.archive_stats.duplicate_count);
    append_uint(out, "archive_evicted_count", search.archive_stats.evicted_count);
    append_bool(out, "archive_truncated", search.archive_stats.truncated);
    if (search.best_loss.has_value()) {
        append_float(out, "best_loss", *search.best_loss);
    }
    out += "\n";
}

auto append_evaluations(std::string& out, const RunStats& stats) -> void {
    out += "[evaluations]\n";
    append_uint(out, "calibration", stats.calibration_evaluations);
    append_uint(out, "search", stats.search_evaluations);
    out += "\n";
}

auto append_timings(std::string& out, const RunStats& stats, std::size_t& cli_elapsed_offset) -> void {
    out += "[timings]\n";
    append_float(out, "validation_problem_ms", stats.validation_problem_ms);
    append_float(out, "calibration_ms", stats.calibration_ms);
    append_float(out, "baseline_ms", stats.baseline_ms);
    append_float(out, "search_ms", stats.search_ms);
    append_float(out, "ranking_finalization_ms", stats.ranking_finalization_ms);
    append_float(out, "total_ms", stats.total_ms);
    out += "cli_elapsed_ms = ";
    cli_elapsed_offset = out.size();
    out += format_cli_elapsed_field(0.0);
    out += "\n\n";
}

} // anonymous namespace

auto format_cli_elapsed_field(const fp elapsed_ms) -> std::string {
    fp value = elapsed_ms;
    if (not std::isfinite(value) or value < 0.0) {
        value = 0.0;
    }
    char buffer[64]{};
    int length = std::snprintf(buffer, sizeof(buffer), "%.3f", value);
    std::string text(buffer, length > 0 ? static_cast<std::size_t>(length) : 0);
    if (text.size() > CLI_ELAPSED_FIELD_WIDTH) {
        length = std::snprintf(buffer, sizeof(buffer), "%.6e", value);
        text.assign(buffer, length > 0 ? static_cast<std::size_t>(length) : 0);
    }
    if (text.size() > CLI_ELAPSED_FIELD_WIDTH) {
        text.resize(CLI_ELAPSED_FIELD_WIDTH);
    }
    return std::string(CLI_ELAPSED_FIELD_WIDTH - text.size(), ' ') + text;
}

auto build_report(const RunResult& result, const ReportContext& context) -> ReportDocument {
    ReportDocument document;
    std::string& out = document.text;
    append_uint(out, "format_version", 1);
    out += "\n\n";

    append_inputs(out, context);
    append_search(out, result.params(), context.sources);
    append_summary(out, result);
    append_evaluations(out, result.stats());
    append_timings(out, result.stats(), document.cli_elapsed_offset);
    append_config(out, result.config());
    append_calibration(out, result.calibration());
    append_baseline(out, result.baseline());
    for (const RankedCandidate& candidate : result.ranked_candidates()) {
        append_candidate(out, candidate);
    }
    while (out.size() >= 2 and out[out.size() - 1] == '\n' and out[out.size() - 2] == '\n') {
        out.pop_back();
    }
    return document;
}

} // namespace clubmoss::cli
