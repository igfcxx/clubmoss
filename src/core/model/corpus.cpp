#include "core/corpus.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace clubmoss {

namespace {

auto language_name(const Language language) -> std::string_view {
    return language == Language::Chinese ? "chinese" : "english";
}

auto is_valid_language(const Language language) noexcept -> bool {
    return language == Language::Chinese or language == Language::English;
}

auto table_name(const CorpusTable table) -> std::string_view {
    switch (table) {
        case CorpusTable::Char:
            return "char_counts";
        case CorpusTable::Pair:
            return "pair_counts";
        case CorpusTable::Bigram:
            return "bigram_counts";
        case CorpusTable::Trigram:
            return "trigram_counts";
    }
    return "char_counts";
}

auto table_field(const Language language, const CorpusTable table, const std::string_view suffix) -> std::string {
    return std::string{language_name(language)} + "." + std::string{table_name(table)} + "."
           + std::string{suffix};
}

auto entry_field(
    const Language language,
    const CorpusTable table,
    const uz entry_index,
    const std::string_view suffix
) -> std::string {
    return table_field(language, table, "entries[" + std::to_string(entry_index) + "]." + std::string{suffix});
}

auto sequence_field(
    const Language language,
    const CorpusTable table,
    const uz entry_index,
    const std::string_view member,
    const uz element_index
) -> std::string {
    return table_field(
        language,
        table,
        "entries[" + std::to_string(entry_index) + "]." + std::string{member} + "["
            + std::to_string(element_index) + "]"
    );
}

auto feature_error(
    const CoreErrorCode code,
    const Language language,
    const CorpusTable table,
    std::string field_path,
    const std::optional<uz> entry_index = std::nullopt,
    const std::optional<uz> element_index = std::nullopt,
    const std::optional<KeyVal> value = std::nullopt
) -> CoreError {
    return CoreError{
        .category = CoreErrorCategory::InvalidFeatures,
        .code = code,
        .context =
            ErrorContext{
                .field_path = std::move(field_path),
                .language = language,
                .table = table,
                .entry_index = entry_index,
                .element_index = element_index,
                .value = value,
            },
    };
}

auto add_count(const uz sum, const std::int64_t count) -> std::optional<uz> {
    if (count < 0) {
        return std::nullopt;
    }
    const auto value = static_cast<uz>(count);
    if (value > std::numeric_limits<uz>::max() - sum) {
        return std::nullopt;
    }
    return sum + value;
}

struct TotalsCheck {
    std::optional<CoreError> error;
    TableTotals totals;
};

auto make_totals(
    const Language language,
    const CorpusTable table,
    const std::int64_t total_raw,
    const std::int64_t retained_raw,
    const uz sum,
    const bool character_table
) -> TotalsCheck {
    if (total_raw < 0) {
        return TotalsCheck{
            .error = feature_error(
                CoreErrorCode::InvalidCount,
                language,
                table,
                table_field(language, table, "total_occurrences")
            ),
        };
    }
    if (retained_raw < 0) {
        return TotalsCheck{
            .error = feature_error(
                CoreErrorCode::InvalidCount,
                language,
                table,
                table_field(language, table, "retained_occurrences")
            ),
        };
    }
    const uz total = static_cast<uz>(total_raw);
    const uz retained = static_cast<uz>(retained_raw);
    if (sum != retained) {
        return TotalsCheck{
            .error = feature_error(
                CoreErrorCode::SumMismatch,
                language,
                table,
                table_field(language, table, "retained_occurrences")
            ),
        };
    }
    if (total == 0) {
        return TotalsCheck{
            .error = feature_error(
                CoreErrorCode::NonPositiveTotal,
                language,
                table,
                table_field(language, table, "total_occurrences")
            ),
        };
    }
    if (retained > total) {
        return TotalsCheck{
            .error = feature_error(
                CoreErrorCode::RetainedExceedsTotal,
                language,
                table,
                table_field(language, table, "retained_occurrences")
            ),
        };
    }
    if (character_table and total != retained) {
        return TotalsCheck{
            .error = feature_error(
                CoreErrorCode::SumMismatch,
                language,
                table,
                table_field(language, table, "total_occurrences")
            ),
        };
    }
    return TotalsCheck{
        .totals =
            TableTotals{
                .total_occurrences = total,
                .retained_occurrences = retained,
                .retained_ratio = static_cast<fp>(retained) / static_cast<fp>(total),
            },
    };
}

auto decode_gram_key(const std::string& raw) -> std::optional<KeyVal> {
    if (raw.size() != 1 or raw.front() == ' ') {
        return std::nullopt;
    }
    return KeyVal::of_folded(raw.front());
}

auto decode_pair_symbol(const std::string& raw) -> std::optional<PairSymbol> {
    if (raw.size() != 1) {
        return std::nullopt;
    }
    return PairSymbol::of_folded(raw.front());
}

auto pair_sequence_key(const PairFreqEntry& entry) -> std::string {
    return std::string{entry.keys[0].raw(), entry.keys[1].raw()};
}

template <uz N>
auto ngram_sequence_key(const NgramFreqEntry<N>& entry) -> std::string {
    std::string key;
    key.reserve(N);
    for (const KeyVal value : entry.keys) {
        key.push_back(value.raw());
    }
    return key;
}

auto frequency_of(const uz count, const uz retained) -> fp {
    return static_cast<fp>(count) / static_cast<fp>(retained);
}

} // anonymous namespace

auto CorpusProfile::build(const Language language, const ProfileDraft& draft)
    -> std::expected<CorpusProfile, CoreError> {
    if (not is_valid_language(language)) {
        return std::unexpected(CoreError{
            .category = CoreErrorCategory::InvalidFeatures,
            .code = CoreErrorCode::OutOfRange,
            .context = ErrorContext{.field_path = "language", .language = language},
        });
    }

    CorpusProfile profile;
    profile.language_ = language;

    // --- character table ---
    if (draft.char_counts.entries.empty()) {
        return std::unexpected(feature_error(
            CoreErrorCode::EmptyTable,
            language,
            CorpusTable::Char,
            table_field(language, CorpusTable::Char, "entries")
        ));
    }
    {
        std::array<bool, 128> seen{};
        uz sum = 0;
        for (uz entry_index = 0; entry_index < draft.char_counts.entries.size(); ++entry_index) {
            const CharCountDraft& raw = draft.char_counts.entries[entry_index];
            const auto key = raw.key.size() == 1 ? KeyVal::of_folded(raw.key.front()) : std::nullopt;
            if (not key.has_value()) {
                return std::unexpected(feature_error(
                    CoreErrorCode::InvalidKeySymbol,
                    language,
                    CorpusTable::Char,
                    entry_field(language, CorpusTable::Char, entry_index, "key"),
                    entry_index
                ));
            }
            if (raw.count < 0) {
                return std::unexpected(feature_error(
                    CoreErrorCode::InvalidCount,
                    language,
                    CorpusTable::Char,
                    entry_field(language, CorpusTable::Char, entry_index, "count"),
                    entry_index
                ));
            }
            const auto index = static_cast<uz>(static_cast<unsigned char>(key->raw()));
            if (seen[index]) {
                return std::unexpected(feature_error(
                    CoreErrorCode::DuplicateEntry,
                    language,
                    CorpusTable::Char,
                    entry_field(language, CorpusTable::Char, entry_index, "key"),
                    entry_index
                ));
            }
            seen[index] = true;
            const auto next_sum = add_count(sum, raw.count);
            if (not next_sum.has_value()) {
                return std::unexpected(feature_error(
                    CoreErrorCode::InvalidCount,
                    language,
                    CorpusTable::Char,
                    entry_field(language, CorpusTable::Char, entry_index, "count"),
                    entry_index
                ));
            }
            sum = *next_sum;
            profile.char_entries_.push_back(CharFreqEntry{
                .key = *key,
                .count = static_cast<uz>(raw.count),
                .freq = 0.0,
            });
        }
        for (const KeyVal value : KeyVal::all()) {
            if (not seen[static_cast<uz>(static_cast<unsigned char>(value.raw()))]) {
                return std::unexpected(feature_error(
                    CoreErrorCode::IncompleteCharacterTable,
                    language,
                    CorpusTable::Char,
                    table_field(language, CorpusTable::Char, "entries"),
                    std::nullopt,
                    std::nullopt,
                    value
                ));
            }
        }
        auto totals = make_totals(
            language,
            CorpusTable::Char,
            draft.char_counts.total_occurrences,
            draft.char_counts.retained_occurrences,
            sum,
            true
        );
        if (totals.error.has_value()) {
            return std::unexpected(std::move(*totals.error));
        }
        profile.char_totals_ = totals.totals;
        for (CharFreqEntry& entry : profile.char_entries_) {
            entry.freq = frequency_of(entry.count, profile.char_totals_.retained_occurrences);
        }
        std::ranges::sort(profile.char_entries_, [](const CharFreqEntry& left, const CharFreqEntry& right) {
            if (left.count != right.count) {
                return left.count > right.count;
            }
            return left.key < right.key;
        });
    }

    // --- spaced pair table ---
    if (draft.pair_counts.entries.empty()) {
        return std::unexpected(feature_error(
            CoreErrorCode::EmptyTable,
            language,
            CorpusTable::Pair,
            table_field(language, CorpusTable::Pair, "entries")
        ));
    }
    if (draft.pair_counts.entries.size() > PAIR_TABLE_LIMIT) {
        return std::unexpected(feature_error(
            CoreErrorCode::TooManyEntries,
            language,
            CorpusTable::Pair,
            table_field(language, CorpusTable::Pair, "entries")
        ));
    }
    {
        std::vector<PairFreqEntry> entries;
        entries.reserve(draft.pair_counts.entries.size());
        std::vector<std::string> seen;
        seen.reserve(draft.pair_counts.entries.size());
        uz sum = 0;
        for (uz entry_index = 0; entry_index < draft.pair_counts.entries.size(); ++entry_index) {
            const GramCountDraft& raw = draft.pair_counts.entries[entry_index];
            if (raw.keys.size() != 2) {
                return std::unexpected(feature_error(
                    CoreErrorCode::InvalidSequenceLength,
                    language,
                    CorpusTable::Pair,
                    entry_field(language, CorpusTable::Pair, entry_index, "keys"),
                    entry_index
                ));
            }
            std::array<PairSymbol, 2> keys{};
            for (uz element_index = 0; element_index < 2; ++element_index) {
                const auto symbol = decode_pair_symbol(raw.keys[element_index]);
                if (not symbol.has_value()) {
                    return std::unexpected(feature_error(
                        CoreErrorCode::InvalidKeySymbol,
                        language,
                        CorpusTable::Pair,
                        sequence_field(
                            language,
                            CorpusTable::Pair,
                            entry_index,
                            "keys",
                            element_index
                        ),
                        entry_index,
                        element_index
                    ));
                }
                keys[element_index] = *symbol;
            }
            if (raw.count <= 0) {
                return std::unexpected(feature_error(
                    CoreErrorCode::InvalidCount,
                    language,
                    CorpusTable::Pair,
                    entry_field(language, CorpusTable::Pair, entry_index, "count"),
                    entry_index
                ));
            }
            PairFreqEntry entry{
                .keys = keys,
                .count = 0,
                .freq = 0.0,
            };
            std::string sequence = pair_sequence_key(entry);
            if (std::ranges::find(seen, sequence) != seen.end()) {
                return std::unexpected(feature_error(
                    CoreErrorCode::DuplicateEntry,
                    language,
                    CorpusTable::Pair,
                    entry_field(language, CorpusTable::Pair, entry_index, "keys"),
                    entry_index
                ));
            }
            const auto next_sum = add_count(sum, raw.count);
            if (not next_sum.has_value()) {
                return std::unexpected(feature_error(
                    CoreErrorCode::InvalidCount,
                    language,
                    CorpusTable::Pair,
                    entry_field(language, CorpusTable::Pair, entry_index, "count"),
                    entry_index
                ));
            }
            sum = *next_sum;
            seen.push_back(std::move(sequence));
            entry.count = static_cast<uz>(raw.count);
            entries.push_back(entry);
        }
        auto totals = make_totals(
            language,
            CorpusTable::Pair,
            draft.pair_counts.total_occurrences,
            draft.pair_counts.retained_occurrences,
            sum,
            false
        );
        if (totals.error.has_value()) {
            return std::unexpected(std::move(*totals.error));
        }
        profile.pair_totals_ = totals.totals;
        for (PairFreqEntry& entry : entries) {
            entry.freq = frequency_of(entry.count, profile.pair_totals_.retained_occurrences);
        }
        std::ranges::sort(entries, [](const PairFreqEntry& left, const PairFreqEntry& right) {
            if (left.count != right.count) {
                return left.count > right.count;
            }
            return pair_sequence_key(left) < pair_sequence_key(right);
        });
        profile.pair_entries_ = std::move(entries);
    }

    // --- unspaced bigram table ---
    if (draft.bigram_counts.entries.empty()) {
        return std::unexpected(feature_error(
            CoreErrorCode::EmptyTable,
            language,
            CorpusTable::Bigram,
            table_field(language, CorpusTable::Bigram, "entries")
        ));
    }
    if (draft.bigram_counts.entries.size() > BIGRAM_TABLE_LIMIT) {
        return std::unexpected(feature_error(
            CoreErrorCode::TooManyEntries,
            language,
            CorpusTable::Bigram,
            table_field(language, CorpusTable::Bigram, "entries")
        ));
    }
    {
        std::vector<NgramFreqEntry<2>> entries;
        entries.reserve(draft.bigram_counts.entries.size());
        std::vector<std::string> seen;
        seen.reserve(draft.bigram_counts.entries.size());
        uz sum = 0;
        for (uz entry_index = 0; entry_index < draft.bigram_counts.entries.size(); ++entry_index) {
            const GramCountDraft& raw = draft.bigram_counts.entries[entry_index];
            if (raw.keys.size() != 2) {
                return std::unexpected(feature_error(
                    CoreErrorCode::InvalidSequenceLength,
                    language,
                    CorpusTable::Bigram,
                    entry_field(language, CorpusTable::Bigram, entry_index, "keys"),
                    entry_index
                ));
            }
            std::array<KeyVal, 2> keys{};
            for (uz element_index = 0; element_index < 2; ++element_index) {
                const auto symbol = decode_gram_key(raw.keys[element_index]);
                if (not symbol.has_value()) {
                    return std::unexpected(feature_error(
                        CoreErrorCode::InvalidKeySymbol,
                        language,
                        CorpusTable::Bigram,
                        sequence_field(
                            language,
                            CorpusTable::Bigram,
                            entry_index,
                            "keys",
                            element_index
                        ),
                        entry_index,
                        element_index
                    ));
                }
                keys[element_index] = *symbol;
            }
            if (raw.count <= 0) {
                return std::unexpected(feature_error(
                    CoreErrorCode::InvalidCount,
                    language,
                    CorpusTable::Bigram,
                    entry_field(language, CorpusTable::Bigram, entry_index, "count"),
                    entry_index
                ));
            }
            NgramFreqEntry<2> entry{
                .keys = keys,
                .count = 0,
                .freq = 0.0,
            };
            std::string sequence = ngram_sequence_key(entry);
            if (std::ranges::find(seen, sequence) != seen.end()) {
                return std::unexpected(feature_error(
                    CoreErrorCode::DuplicateEntry,
                    language,
                    CorpusTable::Bigram,
                    entry_field(language, CorpusTable::Bigram, entry_index, "keys"),
                    entry_index
                ));
            }
            const auto next_sum = add_count(sum, raw.count);
            if (not next_sum.has_value()) {
                return std::unexpected(feature_error(
                    CoreErrorCode::InvalidCount,
                    language,
                    CorpusTable::Bigram,
                    entry_field(language, CorpusTable::Bigram, entry_index, "count"),
                    entry_index
                ));
            }
            sum = *next_sum;
            seen.push_back(std::move(sequence));
            entry.count = static_cast<uz>(raw.count);
            entries.push_back(entry);
        }
        auto totals = make_totals(
            language,
            CorpusTable::Bigram,
            draft.bigram_counts.total_occurrences,
            draft.bigram_counts.retained_occurrences,
            sum,
            false
        );
        if (totals.error.has_value()) {
            return std::unexpected(std::move(*totals.error));
        }
        profile.bigram_totals_ = totals.totals;
        for (NgramFreqEntry<2>& entry : entries) {
            entry.freq = frequency_of(entry.count, profile.bigram_totals_.retained_occurrences);
        }
        std::ranges::sort(entries, [](const NgramFreqEntry<2>& left, const NgramFreqEntry<2>& right) {
            if (left.count != right.count) {
                return left.count > right.count;
            }
            return ngram_sequence_key(left) < ngram_sequence_key(right);
        });
        profile.bigram_entries_ = std::move(entries);
    }

    // --- unspaced trigram table ---
    if (draft.trigram_counts.entries.empty()) {
        return std::unexpected(feature_error(
            CoreErrorCode::EmptyTable,
            language,
            CorpusTable::Trigram,
            table_field(language, CorpusTable::Trigram, "entries")
        ));
    }
    if (draft.trigram_counts.entries.size() > TRIGRAM_TABLE_LIMIT) {
        return std::unexpected(feature_error(
            CoreErrorCode::TooManyEntries,
            language,
            CorpusTable::Trigram,
            table_field(language, CorpusTable::Trigram, "entries")
        ));
    }
    {
        std::vector<NgramFreqEntry<3>> entries;
        entries.reserve(draft.trigram_counts.entries.size());
        std::vector<std::string> seen;
        seen.reserve(draft.trigram_counts.entries.size());
        uz sum = 0;
        for (uz entry_index = 0; entry_index < draft.trigram_counts.entries.size(); ++entry_index) {
            const GramCountDraft& raw = draft.trigram_counts.entries[entry_index];
            if (raw.keys.size() != 3) {
                return std::unexpected(feature_error(
                    CoreErrorCode::InvalidSequenceLength,
                    language,
                    CorpusTable::Trigram,
                    entry_field(language, CorpusTable::Trigram, entry_index, "keys"),
                    entry_index
                ));
            }
            std::array<KeyVal, 3> keys{};
            for (uz element_index = 0; element_index < 3; ++element_index) {
                const auto symbol = decode_gram_key(raw.keys[element_index]);
                if (not symbol.has_value()) {
                    return std::unexpected(feature_error(
                        CoreErrorCode::InvalidKeySymbol,
                        language,
                        CorpusTable::Trigram,
                        sequence_field(
                            language,
                            CorpusTable::Trigram,
                            entry_index,
                            "keys",
                            element_index
                        ),
                        entry_index,
                        element_index
                    ));
                }
                keys[element_index] = *symbol;
            }
            if (raw.count <= 0) {
                return std::unexpected(feature_error(
                    CoreErrorCode::InvalidCount,
                    language,
                    CorpusTable::Trigram,
                    entry_field(language, CorpusTable::Trigram, entry_index, "count"),
                    entry_index
                ));
            }
            NgramFreqEntry<3> entry{
                .keys = keys,
                .count = 0,
                .freq = 0.0,
            };
            std::string sequence = ngram_sequence_key(entry);
            if (std::ranges::find(seen, sequence) != seen.end()) {
                return std::unexpected(feature_error(
                    CoreErrorCode::DuplicateEntry,
                    language,
                    CorpusTable::Trigram,
                    entry_field(language, CorpusTable::Trigram, entry_index, "keys"),
                    entry_index
                ));
            }
            const auto next_sum = add_count(sum, raw.count);
            if (not next_sum.has_value()) {
                return std::unexpected(feature_error(
                    CoreErrorCode::InvalidCount,
                    language,
                    CorpusTable::Trigram,
                    entry_field(language, CorpusTable::Trigram, entry_index, "count"),
                    entry_index
                ));
            }
            sum = *next_sum;
            seen.push_back(std::move(sequence));
            entry.count = static_cast<uz>(raw.count);
            entries.push_back(entry);
        }
        auto totals = make_totals(
            language,
            CorpusTable::Trigram,
            draft.trigram_counts.total_occurrences,
            draft.trigram_counts.retained_occurrences,
            sum,
            false
        );
        if (totals.error.has_value()) {
            return std::unexpected(std::move(*totals.error));
        }
        profile.trigram_totals_ = totals.totals;
        for (NgramFreqEntry<3>& entry : entries) {
            entry.freq = frequency_of(entry.count, profile.trigram_totals_.retained_occurrences);
        }
        std::ranges::sort(entries, [](const NgramFreqEntry<3>& left, const NgramFreqEntry<3>& right) {
            if (left.count != right.count) {
                return left.count > right.count;
            }
            return ngram_sequence_key(left) < ngram_sequence_key(right);
        });
        profile.trigram_entries_ = std::move(entries);
    }

    return profile;
}

auto BilingualCorpus::from_profiles(CorpusProfile chinese, CorpusProfile english)
    -> std::expected<BilingualCorpus, CoreError> {
    if (chinese.language() != Language::Chinese) {
        return std::unexpected(CoreError{
            .category = CoreErrorCategory::InvalidFeatures,
            .code = CoreErrorCode::LanguageSlotMismatch,
            .context = ErrorContext{
                .field_path = "chinese.language",
                .language = chinese.language(),
            },
        });
    }
    if (english.language() != Language::English) {
        return std::unexpected(CoreError{
            .category = CoreErrorCategory::InvalidFeatures,
            .code = CoreErrorCode::LanguageSlotMismatch,
            .context = ErrorContext{
                .field_path = "english.language",
                .language = english.language(),
            },
        });
    }
    return BilingualCorpus{std::move(chinese), std::move(english)};
}

} // namespace clubmoss
