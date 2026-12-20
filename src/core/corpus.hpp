#pragma once

#include <array>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "core/errors.hpp"
#include "core/types.hpp"

namespace clubmoss {

inline constexpr uz PAIR_TABLE_LIMIT = 320;
inline constexpr uz BIGRAM_TABLE_LIMIT = 320;
inline constexpr uz TRIGRAM_TABLE_LIMIT = 640;

struct CharCountDraft {
    std::string key{};
    std::int64_t count{};
};

struct GramCountDraft {
    std::vector<std::string> keys{};
    std::int64_t count{};
};

template <typename Entry>
struct CountTableDraft {
    std::int64_t total_occurrences{};
    std::int64_t retained_occurrences{};
    std::vector<Entry> entries{};
};

using CharTableDraft = CountTableDraft<CharCountDraft>;
using GramTableDraft = CountTableDraft<GramCountDraft>;

struct ProfileDraft {
    CharTableDraft char_counts{};
    GramTableDraft pair_counts{};
    GramTableDraft bigram_counts{};
    GramTableDraft trigram_counts{};
};

/// Raw bilingual feature input. May hold invalid values; validate through `build_problem` or `CorpusProfile::build`.
struct BilingualFeatures {
    ProfileDraft chinese{};
    ProfileDraft english{};
};

struct CharCountEntry {
    KeyVal key{};
    uz count{};

    auto operator==(const CharCountEntry&) const -> bool = default;
};

struct PairCountEntry {
    std::array<PairSymbol, 2> keys{};
    uz count{};

    auto operator==(const PairCountEntry&) const -> bool = default;
};

template <uz N>
struct NgramCountEntry {
    std::array<KeyVal, N> keys{};
    uz count{};

    auto operator==(const NgramCountEntry&) const -> bool = default;
};

struct CharFreqEntry {
    KeyVal key{};
    uz count{};
    fp freq{};

    auto operator==(const CharFreqEntry&) const -> bool = default;
};

struct PairFreqEntry {
    std::array<PairSymbol, 2> keys{};
    uz count{};
    fp freq{};

    auto operator==(const PairFreqEntry&) const -> bool = default;
};

template <uz N>
struct NgramFreqEntry {
    std::array<KeyVal, N> keys{};
    uz count{};
    fp freq{};

    auto operator==(const NgramFreqEntry&) const -> bool = default;
};

struct TableTotals {
    uz total_occurrences{};
    uz retained_occurrences{};
    fp retained_ratio{};

    auto operator==(const TableTotals&) const -> bool = default;
};

/// Validated single-language profile with canonical tables and derived frequencies.
class CorpusProfile {
public:
    CorpusProfile(const CorpusProfile&) = default;
    CorpusProfile(CorpusProfile&&) noexcept = default;
    auto operator=(const CorpusProfile&) -> CorpusProfile& = default;
    auto operator=(CorpusProfile&&) noexcept -> CorpusProfile& = default;

    [[nodiscard]] static auto build(Language language, const ProfileDraft& draft)
        -> std::expected<CorpusProfile, CoreError>;

    [[nodiscard]] auto language() const noexcept -> Language {
        return language_;
    }

    [[nodiscard]] auto char_table() const noexcept -> std::span<const CharFreqEntry> {
        return char_entries_;
    }

    [[nodiscard]] auto pair_table() const noexcept -> std::span<const PairFreqEntry> {
        return pair_entries_;
    }

    [[nodiscard]] auto bigram_table() const noexcept -> std::span<const NgramFreqEntry<2>> {
        return bigram_entries_;
    }

    [[nodiscard]] auto trigram_table() const noexcept -> std::span<const NgramFreqEntry<3>> {
        return trigram_entries_;
    }

    [[nodiscard]] auto char_totals() const noexcept -> const TableTotals& {
        return char_totals_;
    }

    [[nodiscard]] auto pair_totals() const noexcept -> const TableTotals& {
        return pair_totals_;
    }

    [[nodiscard]] auto bigram_totals() const noexcept -> const TableTotals& {
        return bigram_totals_;
    }

    [[nodiscard]] auto trigram_totals() const noexcept -> const TableTotals& {
        return trigram_totals_;
    }

private:
    CorpusProfile() noexcept = default;

    Language language_{Language::Chinese};
    std::vector<CharFreqEntry> char_entries_;
    std::vector<PairFreqEntry> pair_entries_;
    std::vector<NgramFreqEntry<2>> bigram_entries_;
    std::vector<NgramFreqEntry<3>> trigram_entries_;
    TableTotals char_totals_{};
    TableTotals pair_totals_{};
    TableTotals bigram_totals_{};
    TableTotals trigram_totals_{};
};

class BilingualCorpus {
public:
    BilingualCorpus(const BilingualCorpus&) = default;
    BilingualCorpus(BilingualCorpus&&) noexcept = default;
    auto operator=(const BilingualCorpus&) -> BilingualCorpus& = default;
    auto operator=(BilingualCorpus&&) noexcept -> BilingualCorpus& = default;

    /// Combines two independently validated profiles.
    [[nodiscard]] static auto from_profiles(CorpusProfile chinese, CorpusProfile english) noexcept -> BilingualCorpus {
        return BilingualCorpus{std::move(chinese), std::move(english)};
    }

    [[nodiscard]] auto chinese() const noexcept -> const CorpusProfile& {
        return chinese_;
    }

    [[nodiscard]] auto english() const noexcept -> const CorpusProfile& {
        return english_;
    }

    [[nodiscard]] auto profile(Language language) const noexcept -> const CorpusProfile& {
        return language == Language::English ? english_ : chinese_;
    }

private:
    BilingualCorpus(CorpusProfile chinese, CorpusProfile english) noexcept
        : chinese_{std::move(chinese)}, english_{std::move(english)} {}

    CorpusProfile chinese_;
    CorpusProfile english_;
};

} // namespace clubmoss
