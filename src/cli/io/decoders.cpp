#include "cli/io/decoders.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace clubmoss::cli {

namespace {

auto indexed_path(const std::string& base, const std::size_t index) -> std::string {
    return base + "[" + std::to_string(index) + "]";
}

auto child_path(const std::string& base, const std::string_view name) -> std::string {
    if (base.empty()) {
        return std::string{name};
    }
    return base + "." + std::string{name};
}

auto shape_error(std::string path, const std::string_view reason) -> CliError {
    return cli_error("field-shape", path + ": " + std::string{reason});
}

struct TableView {
    const TomlTable* value{};

    auto operator->() const noexcept -> const TomlTable* {
        return value;
    }

    auto operator*() const noexcept -> const TomlTable& {
        return *value;
    }

    auto at(const std::string& key) const -> const TomlValue& {
        return value->at(key);
    }
};

struct ArrayView {
    const TomlArray* value{};

    auto operator->() const noexcept -> const TomlArray* {
        return value;
    }

    auto operator*() const noexcept -> const TomlArray& {
        return *value;
    }

    auto size() const noexcept -> std::size_t {
        return value->size();
    }

    auto operator[](const std::size_t index) const noexcept -> const TomlValue& {
        return (*value)[index];
    }
};

auto check_keys(
    const TomlTable& table,
    const std::initializer_list<std::string_view> expected,
    const std::string& base
) -> std::optional<CliError> {
    for (const std::string_view name : expected) {
        if (not table.contains(std::string{name})) {
            return shape_error(child_path(base, name), "missing required field");
        }
    }
    for (const auto& [key, value] : table) {
        (void)value;
        bool known = false;
        for (const std::string_view name : expected) {
            if (key == name) {
                known = true;
                break;
            }
        }
        if (not known) {
            return shape_error(child_path(base, key), "unknown field");
        }
    }
    return std::nullopt;
}

auto as_table(const TomlValue& value, const std::string& path)
    -> std::expected<TableView, CliError> {
    if (const auto* table = std::get_if<TomlTable>(&value.data)) {
        return TableView{.value = table};
    }
    return std::unexpected(shape_error(path, "expected a table"));
}

auto as_array(const TomlValue& value, const std::string& path)
    -> std::expected<ArrayView, CliError> {
    if (const auto* array = std::get_if<TomlArray>(&value.data)) {
        return ArrayView{.value = array};
    }
    return std::unexpected(shape_error(path, "expected an array"));
}

auto as_string(const TomlValue& value, const std::string& path)
    -> std::expected<std::string, CliError> {
    if (const auto* text = std::get_if<std::string>(&value.data)) {
        return *text;
    }
    return std::unexpected(shape_error(path, "expected a string"));
}

auto as_int(const TomlValue& value, const std::string& path)
    -> std::expected<std::int64_t, CliError> {
    if (const auto* integer = std::get_if<std::int64_t>(&value.data)) {
        return *integer;
    }
    return std::unexpected(shape_error(path, "expected an integer"));
}

auto as_real(const TomlValue& value, const std::string& path) -> std::expected<fp, CliError> {
    if (const auto* real = std::get_if<double>(&value.data)) {
        return static_cast<fp>(*real);
    }
    if (const auto* integer = std::get_if<std::int64_t>(&value.data)) {
        return static_cast<fp>(*integer);
    }
    return std::unexpected(shape_error(path, "expected a real number"));
}

auto read_real_array(const TomlValue& value, const std::string& path, const std::size_t expected)
    -> std::expected<std::vector<fp>, CliError> {
    const auto array = as_array(value, path);
    if (not array.has_value()) {
        return std::unexpected(std::move(array.error()));
    }
    if (array->size() != expected) {
        return std::unexpected(shape_error(
            path,
            "expected an array of length " + std::to_string(expected) + ", got "
                + std::to_string(array->size())
        ));
    }
    std::vector<fp> values;
    values.reserve(expected);
    for (std::size_t i = 0; i < array->size(); ++i) {
        const auto item = as_real((*array)[i], indexed_path(path, i));
        if (not item.has_value()) {
            return std::unexpected(std::move(item.error()));
        }
        values.push_back(*item);
    }
    return values;
}

auto read_int_array(const TomlValue& value, const std::string& path, const std::size_t expected)
    -> std::expected<std::vector<std::int64_t>, CliError> {
    const auto array = as_array(value, path);
    if (not array.has_value()) {
        return std::unexpected(std::move(array.error()));
    }
    if (array->size() != expected) {
        return std::unexpected(shape_error(
            path,
            "expected an array of length " + std::to_string(expected) + ", got "
                + std::to_string(array->size())
        ));
    }
    std::vector<std::int64_t> values;
    values.reserve(expected);
    for (std::size_t i = 0; i < array->size(); ++i) {
        const auto item = as_int((*array)[i], indexed_path(path, i));
        if (not item.has_value()) {
            return std::unexpected(std::move(item.error()));
        }
        values.push_back(*item);
    }
    return values;
}

auto read_string_array(const TomlValue& value, const std::string& path)
    -> std::expected<std::vector<std::string>, CliError> {
    const auto array = as_array(value, path);
    if (not array.has_value()) {
        return std::unexpected(std::move(array.error()));
    }
    std::vector<std::string> values;
    values.reserve(array->size());
    for (std::size_t i = 0; i < array->size(); ++i) {
        const auto item = as_string((*array)[i], indexed_path(path, i));
        if (not item.has_value()) {
            return std::unexpected(std::move(item.error()));
        }
        values.push_back(*item);
    }
    return values;
}

auto read_real_pairs(const TomlValue& value, const std::string& path, const std::size_t expected)
    -> std::expected<std::vector<std::array<fp, 2>>, CliError> {
    const auto array = as_array(value, path);
    if (not array.has_value()) {
        return std::unexpected(std::move(array.error()));
    }
    if (array->size() != expected) {
        return std::unexpected(shape_error(
            path,
            "expected an array of length " + std::to_string(expected) + ", got "
                + std::to_string(array->size())
        ));
    }
    std::vector<std::array<fp, 2>> pairs;
    pairs.reserve(expected);
    for (std::size_t i = 0; i < array->size(); ++i) {
        const std::string item_path = indexed_path(path, i);
        const auto pair = read_real_array((*array)[i], item_path, 2);
        if (not pair.has_value()) {
            return std::unexpected(std::move(pair.error()));
        }
        pairs.push_back(std::array<fp, 2>{pair->at(0), pair->at(1)});
    }
    return pairs;
}

auto read_int_matrix(const TomlValue& value, const std::string& path, const std::size_t rows, const std::size_t columns)
    -> std::expected<std::vector<std::vector<std::int64_t>>, CliError> {
    const auto array = as_array(value, path);
    if (not array.has_value()) {
        return std::unexpected(std::move(array.error()));
    }
    if (array->size() != rows) {
        return std::unexpected(shape_error(
            path,
            "expected an array of length " + std::to_string(rows) + ", got " + std::to_string(array->size())
        ));
    }
    std::vector<std::vector<std::int64_t>> matrix;
    matrix.reserve(rows);
    for (std::size_t i = 0; i < rows; ++i) {
        auto row = read_int_array((*array)[i], indexed_path(path, i), columns);
        if (not row.has_value()) {
            return std::unexpected(std::move(row.error()));
        }
        matrix.push_back(std::move(*row));
    }
    return matrix;
}

auto decode_format_version(const TomlTable& document) -> std::optional<CliError> {
    const auto value = as_int(document.at("format_version"), "format_version");
    if (not value.has_value()) {
        return value.error();
    }
    if (*value != 1) {
        return shape_error("format_version", "unsupported format version; expected 1");
    }
    return std::nullopt;
}

auto decode_layout(const TomlValue& value, const std::string& path) -> std::expected<LayoutDraft, CliError> {
    const auto table = as_table(value, path);
    if (not table.has_value()) {
        return std::unexpected(std::move(table.error()));
    }
    if (auto error = check_keys(**table, {"fixed_keys", "mutable_zones"}, path); error.has_value()) {
        return std::unexpected(std::move(*error));
    }

    LayoutDraft draft;
    const std::string fixed_path = child_path(path, "fixed_keys");
    const auto fixed_array = as_array(table->at("fixed_keys"), fixed_path);
    if (not fixed_array.has_value()) {
        return std::unexpected(std::move(fixed_array.error()));
    }
    for (std::size_t i = 0; i < (*fixed_array)->size(); ++i) {
        const std::string item_path = indexed_path(fixed_path, i);
        const auto item = as_table((**fixed_array)[i], item_path);
        if (not item.has_value()) {
            return std::unexpected(std::move(item.error()));
        }
        if (auto error = check_keys(**item, {"pos", "val"}, item_path); error.has_value()) {
            return std::unexpected(std::move(*error));
        }
        auto pos = as_int(item->at("pos"), child_path(item_path, "pos"));
        if (not pos.has_value()) {
            return std::unexpected(std::move(pos.error()));
        }
        auto val = as_string(item->at("val"), child_path(item_path, "val"));
        if (not val.has_value()) {
            return std::unexpected(std::move(val.error()));
        }
        draft.fixed_keys.push_back(FixedKeyDraft{.pos = *pos, .val = std::move(*val)});
    }

    const std::string zones_path = child_path(path, "mutable_zones");
    const auto zones_array = as_array(table->at("mutable_zones"), zones_path);
    if (not zones_array.has_value()) {
        return std::unexpected(std::move(zones_array.error()));
    }
    for (std::size_t i = 0; i < (*zones_array)->size(); ++i) {
        const std::string item_path = indexed_path(zones_path, i);
        const auto item = as_table((**zones_array)[i], item_path);
        if (not item.has_value()) {
            return std::unexpected(std::move(item.error()));
        }
        if (auto error = check_keys(**item, {"positions", "values"}, item_path); error.has_value()) {
            return std::unexpected(std::move(*error));
        }
        const std::string positions_path = child_path(item_path, "positions");
        const auto positions_array = as_array(item->at("positions"), positions_path);
        if (not positions_array.has_value()) {
            return std::unexpected(std::move(positions_array.error()));
        }
        std::vector<std::int64_t> positions;
        positions.reserve((*positions_array)->size());
        for (std::size_t j = 0; j < (*positions_array)->size(); ++j) {
            auto position = as_int((**positions_array)[j], indexed_path(positions_path, j));
            if (not position.has_value()) {
                return std::unexpected(std::move(position.error()));
            }
            positions.push_back(*position);
        }
        auto values = read_string_array(item->at("values"), child_path(item_path, "values"));
        if (not values.has_value()) {
            return std::unexpected(std::move(values.error()));
        }
        draft.zones.push_back(ZoneDraft{.positions = std::move(positions), .values = std::move(*values)});
    }
    return draft;
}

auto decode_metric(const TomlValue& value, const std::string& path) -> std::expected<MetricDraft, CliError> {
    const auto table = as_table(value, path);
    if (not table.has_value()) {
        return std::unexpected(std::move(table.error()));
    }
    if (auto error = check_keys(
            **table,
            {"key_costs", "coordinates", "fingers", "finger_bases", "pain_levels", "pain_costs"},
            path
        );
        error.has_value()) {
        return std::unexpected(std::move(*error));
    }

    MetricDraft draft;
    auto key_costs = read_real_array(table->at("key_costs"), child_path(path, "key_costs"), KEY_COUNT);
    if (not key_costs.has_value()) {
        return std::unexpected(std::move(key_costs.error()));
    }
    for (std::size_t i = 0; i < KEY_COUNT; ++i) {
        draft.key_costs[i] = (*key_costs)[i];
    }

    auto coordinates = read_real_pairs(table->at("coordinates"), child_path(path, "coordinates"), KEY_COUNT);
    if (not coordinates.has_value()) {
        return std::unexpected(std::move(coordinates.error()));
    }
    for (std::size_t i = 0; i < KEY_COUNT; ++i) {
        draft.coordinates[i] = (*coordinates)[i];
    }

    auto fingers = read_int_array(table->at("fingers"), child_path(path, "fingers"), KEY_COUNT);
    if (not fingers.has_value()) {
        return std::unexpected(std::move(fingers.error()));
    }
    for (std::size_t i = 0; i < KEY_COUNT; ++i) {
        draft.fingers[i] = (*fingers)[i];
    }

    auto finger_bases = read_real_pairs(table->at("finger_bases"), child_path(path, "finger_bases"), FINGER_COUNT);
    if (not finger_bases.has_value()) {
        return std::unexpected(std::move(finger_bases.error()));
    }
    for (std::size_t i = 0; i < FINGER_COUNT; ++i) {
        draft.finger_bases[i] = (*finger_bases)[i];
    }

    auto pain_levels = read_int_matrix(
        table->at("pain_levels"),
        child_path(path, "pain_levels"),
        KEY_COUNT,
        KEY_COUNT
    );
    if (not pain_levels.has_value()) {
        return std::unexpected(std::move(pain_levels.error()));
    }
    for (std::size_t a = 0; a < KEY_COUNT; ++a) {
        for (std::size_t b = 0; b < KEY_COUNT; ++b) {
            draft.pain_levels[a][b] = (*pain_levels)[a][b];
        }
    }

    auto pain_costs = read_real_array(table->at("pain_costs"), child_path(path, "pain_costs"), PAIN_LEVEL_COUNT);
    if (not pain_costs.has_value()) {
        return std::unexpected(std::move(pain_costs.error()));
    }
    for (std::size_t i = 0; i < PAIN_LEVEL_COUNT; ++i) {
        draft.pain_costs[i] = (*pain_costs)[i];
    }
    return draft;
}

auto decode_limits(const TomlValue& value, const std::string& path) -> std::expected<VetoLimitsDraft, CliError> {
    const auto table = as_table(value, path);
    if (not table.has_value()) {
        return std::unexpected(std::move(table.error()));
    }
    if (auto error = check_keys(
            **table,
            {
                "finger_use_limits", "finger_mov_limits", "hand_use_imbalance_limit", "hand_mov_imbalance_limit",
                "allowed_pain_level", "top_k_ngrams",
            },
            path
        );
        error.has_value()) {
        return std::unexpected(std::move(*error));
    }

    VetoLimitsDraft draft;
    auto use = read_real_array(
        table->at("finger_use_limits"),
        child_path(path, "finger_use_limits"),
        FINGER_COUNT
    );
    if (not use.has_value()) {
        return std::unexpected(std::move(use.error()));
    }
    for (std::size_t i = 0; i < FINGER_COUNT; ++i) {
        draft.finger_use_limits[i] = (*use)[i];
    }
    auto move = read_real_array(
        table->at("finger_mov_limits"),
        child_path(path, "finger_mov_limits"),
        FINGER_COUNT
    );
    if (not move.has_value()) {
        return std::unexpected(std::move(move.error()));
    }
    for (std::size_t i = 0; i < FINGER_COUNT; ++i) {
        draft.finger_mov_limits[i] = (*move)[i];
    }
    auto hand_use = as_real(
        table->at("hand_use_imbalance_limit"),
        child_path(path, "hand_use_imbalance_limit")
    );
    if (not hand_use.has_value()) {
        return std::unexpected(std::move(hand_use.error()));
    }
    draft.hand_use_imbalance_limit = *hand_use;
    auto hand_move = as_real(
        table->at("hand_mov_imbalance_limit"),
        child_path(path, "hand_mov_imbalance_limit")
    );
    if (not hand_move.has_value()) {
        return std::unexpected(std::move(hand_move.error()));
    }
    draft.hand_mov_imbalance_limit = *hand_move;
    auto allowed = as_int(table->at("allowed_pain_level"), child_path(path, "allowed_pain_level"));
    if (not allowed.has_value()) {
        return std::unexpected(std::move(allowed.error()));
    }
    draft.allowed_pain_level = *allowed;
    auto top_k = as_int(table->at("top_k_ngrams"), child_path(path, "top_k_ngrams"));
    if (not top_k.has_value()) {
        return std::unexpected(std::move(top_k.error()));
    }
    draft.top_k_ngrams = *top_k;
    return draft;
}

auto decode_weights(const TomlValue& value, const std::string& path) -> std::expected<MetricWeightsDraft, CliError> {
    const auto table = as_table(value, path);
    if (not table.has_value()) {
        return std::unexpected(std::move(table.error()));
    }
    if (auto error = check_keys(**table, {"chinese", "english"}, path); error.has_value()) {
        return std::unexpected(std::move(*error));
    }

    MetricWeightsDraft draft;
    constexpr std::array<std::string_view, LANGUAGE_COUNT> language_names{"chinese", "english"};
    constexpr std::array<std::string_view, METRIC_COUNT> metric_names{"key_cost", "dis_cost", "seq_cost"};
    for (std::size_t language = 0; language < LANGUAGE_COUNT; ++language) {
        const std::string language_path = child_path(path, language_names[language]);
        const auto language_table = as_table(table->at(std::string{language_names[language]}), language_path);
        if (not language_table.has_value()) {
            return std::unexpected(std::move(language_table.error()));
        }
        if (auto error = check_keys(**language_table, {"key_cost", "dis_cost", "seq_cost"}, language_path);
            error.has_value()) {
            return std::unexpected(std::move(*error));
        }
        for (std::size_t metric = 0; metric < METRIC_COUNT; ++metric) {
            const std::string metric_path = child_path(language_path, metric_names[metric]);
            auto weight = as_real(language_table->at(std::string{metric_names[metric]}), metric_path);
            if (not weight.has_value()) {
                return std::unexpected(std::move(weight.error()));
            }
            draft.weights[language][metric] = *weight;
        }
    }
    return draft;
}

auto decode_engine(const TomlValue& value, const std::string& path) -> std::expected<EngineConfigDraft, CliError> {
    const auto table = as_table(value, path);
    if (not table.has_value()) {
        return std::unexpected(std::move(table.error()));
    }
    if (auto error = check_keys(
            **table,
            {"population_size", "max_epochs", "epoch_stagnation_limit", "max_restarts"},
            path
        );
        error.has_value()) {
        return std::unexpected(std::move(*error));
    }

    EngineConfigDraft draft;
    auto population = as_int(table->at("population_size"), child_path(path, "population_size"));
    if (not population.has_value()) {
        return std::unexpected(std::move(population.error()));
    }
    draft.population_size = *population;
    auto epochs = as_int(table->at("max_epochs"), child_path(path, "max_epochs"));
    if (not epochs.has_value()) {
        return std::unexpected(std::move(epochs.error()));
    }
    draft.max_epochs = *epochs;
    auto stagnation = as_int(table->at("epoch_stagnation_limit"), child_path(path, "epoch_stagnation_limit"));
    if (not stagnation.has_value()) {
        return std::unexpected(std::move(stagnation.error()));
    }
    draft.epoch_stagnation_limit = *stagnation;
    auto restarts = as_int(table->at("max_restarts"), child_path(path, "max_restarts"));
    if (not restarts.has_value()) {
        return std::unexpected(std::move(restarts.error()));
    }
    draft.max_restarts = *restarts;
    return draft;
}

auto decode_char_table(const TomlValue& value, const std::string& path) -> std::expected<CharTableDraft, CliError> {
    const auto table = as_table(value, path);
    if (not table.has_value()) {
        return std::unexpected(std::move(table.error()));
    }
    if (auto error = check_keys(
            **table,
            {"total_occurrences", "retained_occurrences", "entries"},
            path
        );
        error.has_value()) {
        return std::unexpected(std::move(*error));
    }
    auto total = as_int(table->at("total_occurrences"), child_path(path, "total_occurrences"));
    if (not total.has_value()) {
        return std::unexpected(std::move(total.error()));
    }
    auto retained = as_int(table->at("retained_occurrences"), child_path(path, "retained_occurrences"));
    if (not retained.has_value()) {
        return std::unexpected(std::move(retained.error()));
    }
    const std::string entries_path = child_path(path, "entries");
    const auto entries = as_array(table->at("entries"), entries_path);
    if (not entries.has_value()) {
        return std::unexpected(std::move(entries.error()));
    }
    CharTableDraft draft{
        .total_occurrences = *total,
        .retained_occurrences = *retained,
        .entries = {},
    };
    draft.entries.reserve((*entries)->size());
    for (std::size_t i = 0; i < (*entries)->size(); ++i) {
        const std::string item_path = indexed_path(entries_path, i);
        const auto item = as_table((**entries)[i], item_path);
        if (not item.has_value()) {
            return std::unexpected(std::move(item.error()));
        }
        if (auto error = check_keys(**item, {"key", "count"}, item_path); error.has_value()) {
            return std::unexpected(std::move(*error));
        }
        auto key = as_string(item->at("key"), child_path(item_path, "key"));
        if (not key.has_value()) {
            return std::unexpected(std::move(key.error()));
        }
        auto count = as_int(item->at("count"), child_path(item_path, "count"));
        if (not count.has_value()) {
            return std::unexpected(std::move(count.error()));
        }
        draft.entries.push_back(CharCountDraft{.key = std::move(*key), .count = *count});
    }
    return draft;
}

auto decode_gram_table(const TomlValue& value, const std::string& path) -> std::expected<GramTableDraft, CliError> {
    const auto table = as_table(value, path);
    if (not table.has_value()) {
        return std::unexpected(std::move(table.error()));
    }
    if (auto error = check_keys(
            **table,
            {"total_occurrences", "retained_occurrences", "entries"},
            path
        );
        error.has_value()) {
        return std::unexpected(std::move(*error));
    }
    auto total = as_int(table->at("total_occurrences"), child_path(path, "total_occurrences"));
    if (not total.has_value()) {
        return std::unexpected(std::move(total.error()));
    }
    auto retained = as_int(table->at("retained_occurrences"), child_path(path, "retained_occurrences"));
    if (not retained.has_value()) {
        return std::unexpected(std::move(retained.error()));
    }
    const std::string entries_path = child_path(path, "entries");
    const auto entries = as_array(table->at("entries"), entries_path);
    if (not entries.has_value()) {
        return std::unexpected(std::move(entries.error()));
    }
    GramTableDraft draft{
        .total_occurrences = *total,
        .retained_occurrences = *retained,
        .entries = {},
    };
    draft.entries.reserve((*entries)->size());
    for (std::size_t i = 0; i < (*entries)->size(); ++i) {
        const std::string item_path = indexed_path(entries_path, i);
        const auto item = as_table((**entries)[i], item_path);
        if (not item.has_value()) {
            return std::unexpected(std::move(item.error()));
        }
        if (auto error = check_keys(**item, {"keys", "count"}, item_path); error.has_value()) {
            return std::unexpected(std::move(*error));
        }
        auto keys = read_string_array(item->at("keys"), child_path(item_path, "keys"));
        if (not keys.has_value()) {
            return std::unexpected(std::move(keys.error()));
        }
        auto count = as_int(item->at("count"), child_path(item_path, "count"));
        if (not count.has_value()) {
            return std::unexpected(std::move(count.error()));
        }
        draft.entries.push_back(GramCountDraft{.keys = std::move(*keys), .count = *count});
    }
    return draft;
}

auto decode_profile(const TomlValue& value, const std::string& path) -> std::expected<ProfileDraft, CliError> {
    const auto table = as_table(value, path);
    if (not table.has_value()) {
        return std::unexpected(std::move(table.error()));
    }
    if (auto error = check_keys(
            **table,
            {"char_counts", "pair_counts", "bigram_counts", "trigram_counts"},
            path
        );
        error.has_value()) {
        return std::unexpected(std::move(*error));
    }
    auto chars = decode_char_table(table->at("char_counts"), child_path(path, "char_counts"));
    if (not chars.has_value()) {
        return std::unexpected(std::move(chars.error()));
    }
    auto pairs = decode_gram_table(table->at("pair_counts"), child_path(path, "pair_counts"));
    if (not pairs.has_value()) {
        return std::unexpected(std::move(pairs.error()));
    }
    auto bigrams = decode_gram_table(table->at("bigram_counts"), child_path(path, "bigram_counts"));
    if (not bigrams.has_value()) {
        return std::unexpected(std::move(bigrams.error()));
    }
    auto trigrams = decode_gram_table(table->at("trigram_counts"), child_path(path, "trigram_counts"));
    if (not trigrams.has_value()) {
        return std::unexpected(std::move(trigrams.error()));
    }
    return ProfileDraft{
        .char_counts = std::move(*chars),
        .pair_counts = std::move(*pairs),
        .bigram_counts = std::move(*bigrams),
        .trigram_counts = std::move(*trigrams),
    };
}

} // anonymous namespace

auto decode_features(const TomlTable& document) -> std::expected<BilingualFeatures, CliError> {
    if (auto error = check_keys(document, {"format_version", "chinese", "english"}, ""); error.has_value()) {
        return std::unexpected(std::move(*error));
    }
    if (auto error = decode_format_version(document); error.has_value()) {
        return std::unexpected(std::move(*error));
    }
    auto chinese = decode_profile(document.at("chinese"), "chinese");
    if (not chinese.has_value()) {
        return std::unexpected(std::move(chinese.error()));
    }
    auto english = decode_profile(document.at("english"), "english");
    if (not english.has_value()) {
        return std::unexpected(std::move(english.error()));
    }
    return BilingualFeatures{.chinese = std::move(*chinese), .english = std::move(*english)};
}

auto decode_config(const TomlTable& document) -> std::expected<ConfigDraft, CliError> {
    if (auto error = check_keys(
            document,
            {"format_version", "layout", "metric", "limits", "weights", "engine"},
            ""
        );
        error.has_value()) {
        return std::unexpected(std::move(*error));
    }
    if (auto error = decode_format_version(document); error.has_value()) {
        return std::unexpected(std::move(*error));
    }
    auto layout = decode_layout(document.at("layout"), "layout");
    if (not layout.has_value()) {
        return std::unexpected(std::move(layout.error()));
    }
    auto metric = decode_metric(document.at("metric"), "metric");
    if (not metric.has_value()) {
        return std::unexpected(std::move(metric.error()));
    }
    auto limits = decode_limits(document.at("limits"), "limits");
    if (not limits.has_value()) {
        return std::unexpected(std::move(limits.error()));
    }
    auto weights = decode_weights(document.at("weights"), "weights");
    if (not weights.has_value()) {
        return std::unexpected(std::move(weights.error()));
    }
    auto engine = decode_engine(document.at("engine"), "engine");
    if (not engine.has_value()) {
        return std::unexpected(std::move(engine.error()));
    }
    return ConfigDraft{
        .layout = std::move(*layout),
        .metric = std::move(*metric),
        .limits = std::move(*limits),
        .weights = std::move(*weights),
        .engine = std::move(*engine),
    };
}

} // namespace clubmoss::cli
