#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

#include "core/corpus.hpp"
#include "core/errors.hpp"
#include "core/types.hpp"

namespace {

using namespace clubmoss;

auto char_counts(std::vector<std::pair<char, std::int64_t>> overrides) -> std::vector<CharCountDraft> {
    std::vector<CharCountDraft> entries;
    for (const KeyVal value : KeyVal::all()) {
        std::int64_t count = 0;
        for (const auto& [key, override_count] : overrides) {
            if (key == value.raw()) {
                count = override_count;
            }
        }
        entries.push_back(CharCountDraft{.key = std::string(1, value.raw()), .count = count});
    }
    return entries;
}

auto gram(std::vector<std::string> keys, std::int64_t count) -> GramCountDraft {
    return GramCountDraft{.keys = std::move(keys), .count = count};
}

auto chinese_profile() -> ProfileDraft {
    ProfileDraft profile;
    profile.char_counts = CharTableDraft{
        .total_occurrences = 5,
        .retained_occurrences = 5,
        .entries = char_counts({{'N', 1}, {'I', 1}, {'H', 1}, {'A', 1}, {'O', 1}}),
    };
    profile.pair_counts = GramTableDraft{
        .total_occurrences = 5,
        .retained_occurrences = 5,
        .entries = {
            gram({"N", "I"}, 1),
            gram({"I", " "}, 1),
            gram({" ", "H"}, 1),
            gram({"H", "A"}, 1),
            gram({"A", "O"}, 1),
        },
    };
    profile.bigram_counts = GramTableDraft{
        .total_occurrences = 3,
        .retained_occurrences = 3,
        .entries = {
            gram({"N", "I"}, 1),
            gram({"H", "A"}, 1),
            gram({"A", "O"}, 1),
        },
    };
    profile.trigram_counts = GramTableDraft{
        .total_occurrences = 1,
        .retained_occurrences = 1,
        .entries = {gram({"H", "A", "O"}, 1)},
    };
    return profile;
}

auto english_profile() -> ProfileDraft {
    ProfileDraft profile;
    profile.char_counts = CharTableDraft{
        .total_occurrences = 5,
        .retained_occurrences = 5,
        .entries = char_counts({{'H', 1}, {'E', 1}, {'L', 2}, {'O', 1}}),
    };
    profile.pair_counts = GramTableDraft{
        .total_occurrences = 4,
        .retained_occurrences = 4,
        .entries = {
            gram({"H", "E"}, 1),
            gram({"E", "L"}, 1),
            gram({"L", "L"}, 1),
            gram({"L", "O"}, 1),
        },
    };
    profile.bigram_counts = GramTableDraft{
        .total_occurrences = 4,
        .retained_occurrences = 4,
        .entries = {
            gram({"H", "E"}, 1),
            gram({"E", "L"}, 1),
            gram({"L", "L"}, 1),
            gram({"L", "O"}, 1),
        },
    };
    profile.trigram_counts = GramTableDraft{
        .total_occurrences = 3,
        .retained_occurrences = 3,
        .entries = {
            gram({"H", "E", "L"}, 1),
            gram({"E", "L", "L"}, 1),
            gram({"L", "L", "O"}, 1),
        },
    };
    return profile;
}

} // anonymous namespace

TEST_SUITE("corpus") {

    TEST_CASE("valid bilingual profiles derive canonical frequency tables") {
        const auto chinese_result = CorpusProfile::build(Language::Chinese, chinese_profile());
        REQUIRE(chinese_result.has_value());
        const CorpusProfile& chinese = *chinese_result;
        CHECK_EQ(chinese.language(), Language::Chinese);

        const auto chars = chinese.char_table();
        REQUIRE_EQ(chars.size(), 30uz);
        CHECK_EQ(chars[0].key.raw(), 'A');
        CHECK_EQ(chars[0].count, 1uz);
        CHECK_EQ(chars[0].freq, doctest::Approx(0.2));
        CHECK_EQ(chars[4].key.raw(), 'O');
        CHECK_EQ(chars[5].key.raw(), ',');
        CHECK_EQ(chars[5].count, 0uz);
        CHECK_EQ(chars[5].freq, doctest::Approx(0.0));
        CHECK_EQ(chinese.char_totals().total_occurrences, 5uz);
        CHECK_EQ(chinese.char_totals().retained_occurrences, 5uz);
        CHECK_EQ(chinese.char_totals().retained_ratio, doctest::Approx(1.0));

        const auto pairs = chinese.pair_table();
        REQUIRE_EQ(pairs.size(), 5uz);
        CHECK_EQ(pairs[0].keys[0].raw(), ' ');
        CHECK_EQ(pairs[0].keys[1].raw(), 'H');
        CHECK_EQ(pairs[1].keys[0].raw(), 'A');
        CHECK_EQ(pairs[1].keys[1].raw(), 'O');
        CHECK_EQ(pairs[2].keys[0].raw(), 'H');
        CHECK_EQ(pairs[2].keys[1].raw(), 'A');
        CHECK_EQ(pairs[3].keys[0].raw(), 'I');
        CHECK_EQ(pairs[3].keys[1].raw(), ' ');
        CHECK_EQ(pairs[4].keys[0].raw(), 'N');
        CHECK_EQ(pairs[4].keys[1].raw(), 'I');
        CHECK_EQ(pairs[0].freq, doctest::Approx(0.2));

        const auto bigrams = chinese.bigram_table();
        REQUIRE_EQ(bigrams.size(), 3uz);
        CHECK_EQ(bigrams[0].keys[0].raw(), 'A');
        CHECK_EQ(bigrams[1].keys[0].raw(), 'H');
        CHECK_EQ(bigrams[2].keys[0].raw(), 'N');
        CHECK_EQ(bigrams[0].freq, doctest::Approx(1.0 / 3.0));

        const auto trigrams = chinese.trigram_table();
        REQUIRE_EQ(trigrams.size(), 1uz);
        CHECK_EQ(trigrams[0].keys[0].raw(), 'H');
        CHECK_EQ(trigrams[0].keys[2].raw(), 'O');
        CHECK_EQ(trigrams[0].freq, doctest::Approx(1.0));

        const auto english_result = CorpusProfile::build(Language::English, english_profile());
        REQUIRE(english_result.has_value());
        CHECK_EQ(english_result->language(), Language::English);
        const auto english_chars = english_result->char_table();
        CHECK_EQ(english_chars[0].key.raw(), 'L');
        CHECK_EQ(english_chars[0].count, 2uz);
        CHECK_EQ(english_chars[0].freq, doctest::Approx(0.4));
        CHECK_EQ(english_chars[1].key.raw(), 'E');
        CHECK_EQ(english_chars[3].key.raw(), 'O');
    }

    TEST_CASE("tables are canonical regardless of input entry order") {
        ProfileDraft reordered = chinese_profile();
        std::ranges::reverse(reordered.pair_counts.entries);
        std::ranges::reverse(reordered.bigram_counts.entries);
        std::ranges::reverse(reordered.char_counts.entries);

        const auto original = CorpusProfile::build(Language::Chinese, chinese_profile());
        const auto shuffled = CorpusProfile::build(Language::Chinese, reordered);
        REQUIRE(original.has_value());
        REQUIRE(shuffled.has_value());
        CHECK(std::ranges::equal(original->char_table(), shuffled->char_table()));
        CHECK(std::ranges::equal(original->pair_table(), shuffled->pair_table()));
        CHECK(std::ranges::equal(original->bigram_table(), shuffled->bigram_table()));
        CHECK(std::ranges::equal(original->trigram_table(), shuffled->trigram_table()));
        CHECK_EQ(original->pair_totals(), shuffled->pair_totals());
    }

    TEST_CASE("lowercase feature symbols fold to uppercase keys and detect duplicates after folding") {
        ProfileDraft draft = chinese_profile();
        draft.char_counts.entries = char_counts({{'N', 1}, {'I', 1}, {'H', 1}, {'A', 1}, {'O', 1}});
        for (auto& entry : draft.char_counts.entries) {
            if (entry.key[0] >= 'A' and entry.key[0] <= 'Z') {
                entry.key[0] = static_cast<char>(entry.key[0] - 'A' + 'a');
            }
        }
        draft.pair_counts.entries[0] = gram({"n", "i"}, 1);
        draft.bigram_counts.entries[0] = gram({"n", "i"}, 1);
        draft.trigram_counts.entries[0] = gram({"h", "a", "o"}, 1);

        const auto folded = CorpusProfile::build(Language::Chinese, draft);
        REQUIRE(folded.has_value());
        CHECK_EQ(folded->char_table()[0].key.raw(), 'A');
        CHECK_EQ(folded->pair_table()[4].keys[0].raw(), 'N');
        CHECK_EQ(folded->bigram_table()[2].keys[1].raw(), 'I');
        CHECK_EQ(folded->trigram_table()[0].keys[0].raw(), 'H');

        ProfileDraft duplicate = chinese_profile();
        duplicate.pair_counts.entries.push_back(gram({"N", "i"}, 1));
        duplicate.pair_counts.total_occurrences = 6;
        duplicate.pair_counts.retained_occurrences = 6;
        const auto duplicate_result = CorpusProfile::build(Language::Chinese, duplicate);
        REQUIRE_FALSE(duplicate_result.has_value());
        CHECK_EQ(duplicate_result.error().category, CoreErrorCategory::InvalidFeatures);
        CHECK_EQ(duplicate_result.error().code, CoreErrorCode::DuplicateEntry);
        CHECK_EQ(duplicate_result.error().context.language, Language::Chinese);
        CHECK_EQ(duplicate_result.error().context.table, CorpusTable::Pair);
        CHECK_EQ(duplicate_result.error().context.entry_index, 5uz);
    }

    TEST_CASE("malformed feature tables are rejected with location context") {
        SUBCASE("empty tables") {
            ProfileDraft draft = chinese_profile();
            draft.bigram_counts.entries.clear();
            const auto result = CorpusProfile::build(Language::Chinese, draft);
            REQUIRE_FALSE(result.has_value());
            CHECK_EQ(result.error().category, CoreErrorCategory::InvalidFeatures);
            CHECK_EQ(result.error().code, CoreErrorCode::EmptyTable);
            CHECK_EQ(result.error().context.table, CorpusTable::Bigram);
            CHECK_EQ(result.error().context.field_path, "chinese.bigram_counts.entries");
        }

        SUBCASE("out-of-domain symbols and spaces outside the pair table") {
            ProfileDraft unknown = chinese_profile();
            unknown.char_counts.entries[0].key = "?";
            const auto unknown_result = CorpusProfile::build(Language::Chinese, unknown);
            REQUIRE_FALSE(unknown_result.has_value());
            CHECK_EQ(unknown_result.error().category, CoreErrorCategory::InvalidFeatures);
            CHECK_EQ(unknown_result.error().code, CoreErrorCode::InvalidKeySymbol);
            CHECK_EQ(unknown_result.error().context.table, CorpusTable::Char);
            CHECK_EQ(unknown_result.error().context.field_path, "chinese.char_counts.entries[0].key");

            ProfileDraft space = chinese_profile();
            space.trigram_counts.entries[0] = gram({"H", " ", "O"}, 1);
            const auto space_result = CorpusProfile::build(Language::Chinese, space);
            REQUIRE_FALSE(space_result.has_value());
            CHECK_EQ(space_result.error().code, CoreErrorCode::InvalidKeySymbol);
            CHECK_EQ(space_result.error().context.table, CorpusTable::Trigram);
            CHECK_EQ(space_result.error().context.entry_index, 0uz);
            CHECK_EQ(space_result.error().context.element_index, 1uz);
            CHECK_EQ(space_result.error().context.field_path, "chinese.trigram_counts.entries[0].keys[1]");
        }

        SUBCASE("wrong gram arity") {
            ProfileDraft draft = chinese_profile();
            draft.bigram_counts.entries[0] = gram({"N", "I", "H"}, 1);
            const auto result = CorpusProfile::build(Language::Chinese, draft);
            REQUIRE_FALSE(result.has_value());
            CHECK_EQ(result.error().category, CoreErrorCategory::InvalidFeatures);
            CHECK_EQ(result.error().code, CoreErrorCode::InvalidSequenceLength);
            CHECK_EQ(result.error().context.table, CorpusTable::Bigram);
            CHECK_EQ(result.error().context.entry_index, 0uz);
        }

        SUBCASE("non-positive gram counts are rejected while zero character counts are legal") {
            ProfileDraft zero_char = chinese_profile();
            zero_char.char_counts.entries[5].count = 0;
            CHECK(CorpusProfile::build(Language::Chinese, zero_char).has_value());

            ProfileDraft negative_char = chinese_profile();
            negative_char.char_counts.entries[5].count = -1;
            const auto negative_char_result = CorpusProfile::build(Language::Chinese, negative_char);
            REQUIRE_FALSE(negative_char_result.has_value());
            CHECK_EQ(negative_char_result.error().code, CoreErrorCode::InvalidCount);
            CHECK_EQ(negative_char_result.error().context.table, CorpusTable::Char);
            CHECK_EQ(negative_char_result.error().context.entry_index, 5uz);

            for (const int64_t bad_count : {std::int64_t{0}, std::int64_t{-3}}) {
                for (const CorpusTable table : {CorpusTable::Pair, CorpusTable::Bigram, CorpusTable::Trigram}) {
                    ProfileDraft draft = chinese_profile();
                    auto* table_draft =
                        table == CorpusTable::Pair     ? &draft.pair_counts
                        : table == CorpusTable::Bigram ? &draft.bigram_counts
                                                       : &draft.trigram_counts;
                    table_draft->entries[0].count = bad_count;
                    const auto result = CorpusProfile::build(Language::Chinese, draft);
                    REQUIRE_FALSE(result.has_value());
                    CHECK_EQ(result.error().category, CoreErrorCategory::InvalidFeatures);
                    CHECK_EQ(result.error().code, CoreErrorCode::InvalidCount);
                    CHECK_EQ(result.error().context.table, table);
                    CHECK_EQ(result.error().context.entry_index, 0uz);
                }
            }
        }

        SUBCASE("the character table must cover all 30 keys exactly once") {
            ProfileDraft missing = chinese_profile();
            missing.char_counts.entries.pop_back();
            const auto missing_result = CorpusProfile::build(Language::Chinese, missing);
            REQUIRE_FALSE(missing_result.has_value());
            CHECK_EQ(missing_result.error().code, CoreErrorCode::IncompleteCharacterTable);
            CHECK_EQ(missing_result.error().context.table, CorpusTable::Char);
            REQUIRE(missing_result.error().context.value.has_value());
            CHECK_EQ(missing_result.error().context.value->raw(), 'Z');

            ProfileDraft duplicate = chinese_profile();
            duplicate.char_counts.entries[1] = duplicate.char_counts.entries[0];
            const auto duplicate_result = CorpusProfile::build(Language::Chinese, duplicate);
            REQUIRE_FALSE(duplicate_result.has_value());
            CHECK_EQ(duplicate_result.error().code, CoreErrorCode::DuplicateEntry);
            CHECK_EQ(duplicate_result.error().context.entry_index, 1uz);
        }
    }

    TEST_CASE("table metadata must agree with entry counts") {
        SUBCASE("retained sum mismatch") {
            ProfileDraft draft = chinese_profile();
            draft.pair_counts.retained_occurrences = 6;
            const auto result = CorpusProfile::build(Language::Chinese, draft);
            REQUIRE_FALSE(result.has_value());
            CHECK_EQ(result.error().category, CoreErrorCategory::InvalidFeatures);
            CHECK_EQ(result.error().code, CoreErrorCode::SumMismatch);
            CHECK_EQ(result.error().context.table, CorpusTable::Pair);
            CHECK_EQ(result.error().context.field_path, "chinese.pair_counts.retained_occurrences");
        }

        SUBCASE("retained cannot exceed total") {
            ProfileDraft draft = chinese_profile();
            draft.bigram_counts.total_occurrences = 2;
            const auto result = CorpusProfile::build(Language::Chinese, draft);
            REQUIRE_FALSE(result.has_value());
            CHECK_EQ(result.error().code, CoreErrorCode::RetainedExceedsTotal);
            CHECK_EQ(result.error().context.table, CorpusTable::Bigram);
        }

        SUBCASE("a zero total cannot describe a profile") {
            ProfileDraft draft = chinese_profile();
            draft.char_counts.total_occurrences = 0;
            draft.char_counts.retained_occurrences = 0;
            for (auto& entry : draft.char_counts.entries) {
                entry.count = 0;
            }
            const auto result = CorpusProfile::build(Language::Chinese, draft);
            REQUIRE_FALSE(result.has_value());
            CHECK_EQ(result.error().code, CoreErrorCode::NonPositiveTotal);
            CHECK_EQ(result.error().context.table, CorpusTable::Char);
        }

        SUBCASE("character totals must equal the effective character count") {
            ProfileDraft draft = chinese_profile();
            draft.char_counts.total_occurrences = 6;
            draft.char_counts.retained_occurrences = 6;
            const auto result = CorpusProfile::build(Language::Chinese, draft);
            REQUIRE_FALSE(result.has_value());
            CHECK_EQ(result.error().code, CoreErrorCode::SumMismatch);
            CHECK_EQ(result.error().context.table, CorpusTable::Char);
        }
    }

    TEST_CASE("gram tables above their size caps are rejected before entry validation") {
        SUBCASE("pair cap is 320") {
            ProfileDraft draft = chinese_profile();
            draft.pair_counts.entries.clear();
            for (const KeyVal first : KeyVal::all()) {
                for (const KeyVal second : KeyVal::all()) {
                    if (draft.pair_counts.entries.size() == PAIR_TABLE_LIMIT + 1) {
                        break;
                    }
                    draft.pair_counts.entries.push_back(
                        gram({std::string(1, first.raw()), std::string(1, second.raw())}, 1)
                    );
                }
                if (draft.pair_counts.entries.size() == PAIR_TABLE_LIMIT + 1) {
                    break;
                }
            }
            draft.pair_counts.total_occurrences = PAIR_TABLE_LIMIT + 1;
            draft.pair_counts.retained_occurrences = PAIR_TABLE_LIMIT + 1;
            const auto result = CorpusProfile::build(Language::Chinese, draft);
            REQUIRE_FALSE(result.has_value());
            CHECK_EQ(result.error().category, CoreErrorCategory::InvalidFeatures);
            CHECK_EQ(result.error().code, CoreErrorCode::TooManyEntries);
            CHECK_EQ(result.error().context.table, CorpusTable::Pair);
            CHECK_EQ(result.error().context.field_path, "chinese.pair_counts.entries");
        }

        SUBCASE("bigram cap is 320 and trigram cap is 640") {
            ProfileDraft bigram = chinese_profile();
            bigram.bigram_counts.entries.clear();
            for (uz i = 0; i < BIGRAM_TABLE_LIMIT + 1; ++i) {
                const KeyVal first = KeyVal::all()[i / KEY_COUNT];
                const KeyVal second = KeyVal::all()[i % KEY_COUNT];
                bigram.bigram_counts.entries.push_back(
                    gram({std::string(1, first.raw()), std::string(1, second.raw())}, 1)
                );
            }
            bigram.bigram_counts.total_occurrences = BIGRAM_TABLE_LIMIT + 1;
            bigram.bigram_counts.retained_occurrences = BIGRAM_TABLE_LIMIT + 1;
            const auto bigram_result = CorpusProfile::build(Language::Chinese, bigram);
            REQUIRE_FALSE(bigram_result.has_value());
            CHECK_EQ(bigram_result.error().code, CoreErrorCode::TooManyEntries);
            CHECK_EQ(bigram_result.error().context.table, CorpusTable::Bigram);

            ProfileDraft trigram = chinese_profile();
            trigram.trigram_counts.entries.clear();
            for (uz i = 0; i < TRIGRAM_TABLE_LIMIT + 1; ++i) {
                const KeyVal first = KeyVal::all()[i / (KEY_COUNT * KEY_COUNT)];
                const KeyVal second = KeyVal::all()[(i / KEY_COUNT) % KEY_COUNT];
                const KeyVal third = KeyVal::all()[i % KEY_COUNT];
                trigram.trigram_counts.entries.push_back(
                    gram({std::string(1, first.raw()), std::string(1, second.raw()), std::string(1, third.raw())}, 1)
                );
            }
            trigram.trigram_counts.total_occurrences = TRIGRAM_TABLE_LIMIT + 1;
            trigram.trigram_counts.retained_occurrences = TRIGRAM_TABLE_LIMIT + 1;
            const auto trigram_result = CorpusProfile::build(Language::Chinese, trigram);
            REQUIRE_FALSE(trigram_result.has_value());
            CHECK_EQ(trigram_result.error().code, CoreErrorCode::TooManyEntries);
            CHECK_EQ(trigram_result.error().context.table, CorpusTable::Trigram);
        }
    }

    TEST_CASE("the language comes from the profile slot") {
        const auto english_result = CorpusProfile::build(Language::English, english_profile());
        REQUIRE(english_result.has_value());
        CHECK_EQ(english_result->language(), Language::English);

        ProfileDraft invalid = english_profile();
        invalid.pair_counts.entries.clear();
        const auto failed = CorpusProfile::build(Language::English, invalid);
        REQUIRE_FALSE(failed.has_value());
        CHECK_EQ(failed.error().category, CoreErrorCategory::InvalidFeatures);
        CHECK_EQ(failed.error().context.language, Language::English);
        CHECK_EQ(failed.error().context.table, CorpusTable::Pair);
        CHECK_EQ(failed.error().context.field_path, "english.pair_counts.entries");
    }

    TEST_CASE("a profile rejects a language label outside the enum domain") {
        for (const Language invalid : {static_cast<Language>(2), static_cast<Language>(255)}) {
            const auto result = CorpusProfile::build(invalid, chinese_profile());
            REQUIRE_FALSE(result.has_value());
            CHECK_EQ(result.error().category, CoreErrorCategory::InvalidFeatures);
            CHECK_EQ(result.error().code, CoreErrorCode::OutOfRange);
            CHECK_EQ(result.error().context.field_path, "language");
            CHECK_EQ(result.error().context.language, invalid);
            CHECK_FALSE(result.error().context.table.has_value());
        }
    }

    TEST_CASE("a bilingual corpus accepts only profiles in their matching language slots") {
        const auto chinese = CorpusProfile::build(Language::Chinese, chinese_profile());
        const auto english = CorpusProfile::build(Language::English, english_profile());
        REQUIRE(chinese.has_value());
        REQUIRE(english.has_value());

        const auto matching = BilingualCorpus::from_profiles(*chinese, *english);
        REQUIRE(matching.has_value());
        CHECK_EQ(matching->chinese().language(), Language::Chinese);
        CHECK_EQ(matching->english().language(), Language::English);
        CHECK_EQ(matching->chinese().char_totals().retained_occurrences, 5uz);
        CHECK_EQ(matching->english().char_totals().retained_occurrences, 5uz);

        const auto swapped = BilingualCorpus::from_profiles(*english, *chinese);
        REQUIRE_FALSE(swapped.has_value());
        CHECK_EQ(swapped.error().category, CoreErrorCategory::InvalidFeatures);
        CHECK_EQ(swapped.error().code, CoreErrorCode::LanguageSlotMismatch);
        CHECK_EQ(to_string(swapped.error().code), "language_slot_mismatch");
        CHECK_EQ(swapped.error().context.field_path, "chinese.language");
        CHECK_EQ(swapped.error().context.language, Language::English);
        CHECK_FALSE(swapped.error().context.table.has_value());

        const auto wrong_english = BilingualCorpus::from_profiles(*chinese, *chinese);
        REQUIRE_FALSE(wrong_english.has_value());
        CHECK_EQ(wrong_english.error().code, CoreErrorCode::LanguageSlotMismatch);
        CHECK_EQ(wrong_english.error().context.field_path, "english.language");
        CHECK_EQ(wrong_english.error().context.language, Language::Chinese);

        const auto both_wrong = BilingualCorpus::from_profiles(*english, *english);
        REQUIRE_FALSE(both_wrong.has_value());
        CHECK_EQ(both_wrong.error().code, CoreErrorCode::LanguageSlotMismatch);
        CHECK_EQ(both_wrong.error().context.field_path, "chinese.language");
        CHECK_EQ(both_wrong.error().context.language, Language::English);
    }
}
