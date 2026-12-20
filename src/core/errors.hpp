#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "core/types.hpp"

namespace clubmoss {

enum class CoreErrorCategory : std::uint8_t {
    InvalidFeatures = 0,
    InvalidConfig,
    InvalidBaseline,
    InvalidLayout,
    InvalidSearchParams,
    CalibrationMismatch,
    InternalError,
};

/// Stable fine-grained codes. Values are append-only; existing meanings never change.
enum class CoreErrorCode : std::uint8_t {
    NotFinite = 0,
    OutOfRange,
    EmptyTable,
    InvalidKeySymbol,
    InvalidSequenceLength,
    InvalidCount,
    DuplicateEntry,
    TooManyEntries,
    SumMismatch,
    RetainedExceedsTotal,
    NonPositiveTotal,
    IncompleteCharacterTable,
    EmptyZone,
    SingletonZone,
    ZoneSetMismatch,
    InvalidKeyPosition,
    InvalidKeyValue,
    DuplicateKeyPos,
    DuplicateKeyVal,
    IncompleteCoverage,
    FixedKeyMismatch,
    ZoneValueMismatch,
    LayoutNotAccepted,
    BaselineRejected,
    BudgetNotPositive,
    TopKNotPositive,
    FlawPenaltyInvalid,
    TimeLimitNotPositive,
    CalibrationSlotMissing,
    CalibrationRangeInvalid,
    ConstantRangeDeviation,
    InternalInvariantViolation,
    LanguageSlotMismatch,
    CalibrationDomainMismatch,
    MonotonicClockMissing,
};

/// Structured location data; never contains user-facing prose.
struct ErrorContext {
    std::string field_path{};
    std::optional<Language> language{};
    std::optional<CorpusTable> table{};
    std::optional<std::size_t> entry_index{};
    std::optional<std::size_t> zone_index{};
    std::optional<std::size_t> element_index{};
    std::optional<KeyPos> position{};
    std::optional<KeyVal> value{};
    std::optional<MetricSlot> slot{};

    auto operator==(const ErrorContext&) const -> bool = default;
};

struct CoreError {
    CoreErrorCategory category{CoreErrorCategory::InternalError};
    CoreErrorCode code{CoreErrorCode::InternalInvariantViolation};
    ErrorContext context{};

    auto operator==(const CoreError&) const -> bool = default;
};

[[nodiscard]] auto to_string(CoreErrorCategory category) -> std::string_view;
[[nodiscard]] auto to_string(CoreErrorCode code) -> std::string_view;

} // namespace clubmoss
