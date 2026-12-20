#pragma once

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>

namespace clubmoss {

using uz = std::size_t;
using fp = double;

inline constexpr uz KEY_COUNT = 30;
inline constexpr uz ROW_COUNT = 3;
inline constexpr uz COL_COUNT = 10;
inline constexpr uz FINGER_COUNT = 10;
inline constexpr uz PAIN_LEVEL_COUNT = 5;
inline constexpr uz LANGUAGE_COUNT = 2;
inline constexpr uz METRIC_COUNT = 3;
inline constexpr uz METRIC_SLOT_COUNT = LANGUAGE_COUNT * METRIC_COUNT;

enum class Language : std::uint8_t {
    Chinese = 0,
    English = 1,
};

enum class MetricId : std::uint8_t {
    KeyCost = 0,
    DisCost = 1,
    SeqCost = 2,
};

/// Finger order follows the legacy anatomical order: left pinky to left thumb, then right thumb to right pinky.
enum class Finger : std::uint8_t {
    LeftPinky = 0,
    LeftRing = 1,
    LeftMiddle = 2,
    LeftIndex = 3,
    LeftThumb = 4,
    RightThumb = 5,
    RightIndex = 6,
    RightMiddle = 7,
    RightRing = 8,
    RightPinky = 9,
};

enum class PainLevel : std::uint8_t {
    No = 0,
    Mild = 1,
    Moderate = 2,
    Severe = 3,
    Extreme = 4,
};

/// The four statistics tables of one language profile.
enum class CorpusTable : std::uint8_t {
    Char = 0,
    Pair = 1,
    Bigram = 2,
    Trigram = 3,
};

[[nodiscard]] constexpr auto is_thumb(Finger finger) noexcept -> bool {
    return finger == Finger::LeftThumb or finger == Finger::RightThumb;
}

[[nodiscard]] constexpr auto is_left_hand(Finger finger) noexcept -> bool {
    return std::to_underlying(finger) <= std::to_underlying(Finger::LeftThumb);
}

/// One of the six language x metric slots, ordered Chinese keystroke/movement/sequence then English.
struct MetricSlot {
    Language language{Language::Chinese};
    MetricId metric{MetricId::KeyCost};

    [[nodiscard]] constexpr auto index() const noexcept -> uz {
        return static_cast<uz>(std::to_underlying(language)) * METRIC_COUNT
               + static_cast<uz>(std::to_underlying(metric));
    }

    [[nodiscard]] static constexpr auto from_index(uz index) noexcept -> std::optional<MetricSlot> {
        if (index >= METRIC_SLOT_COUNT) {
            return std::nullopt;
        }
        const auto language_index = index / METRIC_COUNT;
        const auto metric_index = index % METRIC_COUNT;
        return MetricSlot{
            .language = static_cast<Language>(language_index),
            .metric = static_cast<MetricId>(metric_index),
        };
    }

    auto operator==(const MetricSlot&) const -> bool = default;
};

/// Checked physical key position in [0, 30); row-major over the QWERTY 3 x 10 region.
class KeyPos {
public:
    constexpr KeyPos() noexcept = default;

    [[nodiscard]] static constexpr auto of(std::int64_t raw) noexcept -> std::optional<KeyPos> {
        if (raw < 0 or raw >= static_cast<std::int64_t>(KEY_COUNT)) {
            return std::nullopt;
        }
        return KeyPos{static_cast<std::uint8_t>(raw)};
    }

    /// Precondition: `index < KEY_COUNT`.
    [[nodiscard]] static constexpr auto from_index(uz index) noexcept -> KeyPos {
        return KeyPos{static_cast<std::uint8_t>(index)};
    }

    [[nodiscard]] constexpr auto index() const noexcept -> uz {
        return raw_;
    }

    auto operator<=>(const KeyPos&) const -> std::strong_ordering = default;

private:
    explicit constexpr KeyPos(std::uint8_t raw) noexcept : raw_(raw) {}

    std::uint8_t raw_{0};
};

/// Checked key value: uppercase ASCII `A`-`Z` or one of `, . / ;`.
class KeyVal {
public:
    constexpr KeyVal() noexcept = default;

    [[nodiscard]] static constexpr auto of(char raw) noexcept -> std::optional<KeyVal> {
        if ((raw >= 'A' and raw <= 'Z') or raw == ',' or raw == '.' or raw == '/' or raw == ';') {
            return KeyVal{raw};
        }
        return std::nullopt;
    }

    [[nodiscard]] static constexpr auto of_folded(char raw) noexcept -> std::optional<KeyVal> {
        if (raw >= 'a' and raw <= 'z') {
            raw = static_cast<char>(raw - 'a' + 'A');
        }
        return of(raw);
    }

    /// Precondition: `raw` is a member of the key-value domain.
    [[nodiscard]] static constexpr auto from_raw(char raw) noexcept -> KeyVal {
        return KeyVal{raw};
    }

    [[nodiscard]] constexpr auto raw() const noexcept -> char {
        return raw_;
    }

    /// All 30 key values in ASCII ascending order.
    [[nodiscard]] static constexpr auto all() noexcept -> std::array<KeyVal, KEY_COUNT> {
        return {
            KeyVal{','}, KeyVal{'.'}, KeyVal{'/'}, KeyVal{';'},
            KeyVal{'A'}, KeyVal{'B'}, KeyVal{'C'}, KeyVal{'D'}, KeyVal{'E'}, KeyVal{'F'}, KeyVal{'G'}, KeyVal{'H'},
            KeyVal{'I'}, KeyVal{'J'}, KeyVal{'K'}, KeyVal{'L'}, KeyVal{'M'}, KeyVal{'N'}, KeyVal{'O'}, KeyVal{'P'},
            KeyVal{'Q'}, KeyVal{'R'}, KeyVal{'S'}, KeyVal{'T'}, KeyVal{'U'}, KeyVal{'V'}, KeyVal{'W'}, KeyVal{'X'},
            KeyVal{'Y'}, KeyVal{'Z'},
        };
    }

    auto operator<=>(const KeyVal&) const -> std::strong_ordering = default;

private:
    explicit constexpr KeyVal(char raw) noexcept : raw_(raw) {}

    char raw_{'A'};
};

/// A fixed key binding.
struct Key {
    KeyPos pos{};
    KeyVal val{};

    auto operator==(const Key&) const -> bool = default;
};

/// A symbol in the spaced pair table: either a key value or the explicit space symbol.
class PairSymbol {
public:
    constexpr PairSymbol() noexcept = default;

    [[nodiscard]] static constexpr auto space() noexcept -> PairSymbol {
        return PairSymbol{' '};
    }

    [[nodiscard]] static constexpr auto of(KeyVal key) noexcept -> PairSymbol {
        return PairSymbol{key.raw()};
    }

    [[nodiscard]] static constexpr auto of_folded(char raw) noexcept -> std::optional<PairSymbol> {
        if (raw == ' ') {
            return space();
        }
        if (const auto key = KeyVal::of_folded(raw); key.has_value()) {
            return of(*key);
        }
        return std::nullopt;
    }

    /// Precondition: `raw` is a valid key value or a space.
    [[nodiscard]] static constexpr auto from_raw(char raw) noexcept -> PairSymbol {
        return PairSymbol{raw};
    }

    [[nodiscard]] constexpr auto raw() const noexcept -> char {
        return raw_;
    }

    [[nodiscard]] constexpr auto is_space() const noexcept -> bool {
        return raw_ == ' ';
    }

    [[nodiscard]] constexpr auto key() const noexcept -> std::optional<KeyVal> {
        if (is_space()) {
            return std::nullopt;
        }
        return KeyVal::from_raw(raw_);
    }

    auto operator<=>(const PairSymbol&) const -> std::strong_ordering = default;

private:
    explicit constexpr PairSymbol(char raw) noexcept : raw_(raw) {}

    char raw_{' '};
};

struct Coordinate {
    fp x{};
    fp y{};

    auto operator==(const Coordinate&) const -> bool = default;
};

} // namespace clubmoss
