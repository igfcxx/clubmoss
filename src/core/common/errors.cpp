#include "core/errors.hpp"

namespace clubmoss {

auto to_string(CoreErrorCategory category) -> std::string_view {
    switch (category) {
        case CoreErrorCategory::InvalidFeatures:
            return "invalid-features";
        case CoreErrorCategory::InvalidConfig:
            return "invalid-config";
        case CoreErrorCategory::InvalidBaseline:
            return "invalid-baseline";
        case CoreErrorCategory::InvalidLayout:
            return "invalid-layout";
        case CoreErrorCategory::InvalidSearchParams:
            return "invalid-search-params";
        case CoreErrorCategory::CalibrationMismatch:
            return "calibration-mismatch";
        case CoreErrorCategory::InternalError:
            return "internal-error";
    }
    return "internal-error";
}

auto to_string(CoreErrorCode code) -> std::string_view {
    switch (code) {
        case CoreErrorCode::NotFinite:
            return "not_finite";
        case CoreErrorCode::OutOfRange:
            return "out_of_range";
        case CoreErrorCode::EmptyTable:
            return "empty_table";
        case CoreErrorCode::InvalidKeySymbol:
            return "invalid_key_symbol";
        case CoreErrorCode::InvalidSequenceLength:
            return "invalid_sequence_length";
        case CoreErrorCode::InvalidCount:
            return "invalid_count";
        case CoreErrorCode::DuplicateEntry:
            return "duplicate_entry";
        case CoreErrorCode::TooManyEntries:
            return "too_many_entries";
        case CoreErrorCode::SumMismatch:
            return "sum_mismatch";
        case CoreErrorCode::RetainedExceedsTotal:
            return "retained_exceeds_total";
        case CoreErrorCode::NonPositiveTotal:
            return "non_positive_total";
        case CoreErrorCode::IncompleteCharacterTable:
            return "incomplete_character_table";
        case CoreErrorCode::EmptyZone:
            return "empty_zone";
        case CoreErrorCode::SingletonZone:
            return "singleton_zone";
        case CoreErrorCode::ZoneSetMismatch:
            return "zone_set_mismatch";
        case CoreErrorCode::InvalidKeyPosition:
            return "invalid_key_position";
        case CoreErrorCode::InvalidKeyValue:
            return "invalid_key_value";
        case CoreErrorCode::DuplicateKeyPos:
            return "duplicate_key_pos";
        case CoreErrorCode::DuplicateKeyVal:
            return "duplicate_key_val";
        case CoreErrorCode::IncompleteCoverage:
            return "incomplete_coverage";
        case CoreErrorCode::FixedKeyMismatch:
            return "fixed_key_mismatch";
        case CoreErrorCode::ZoneValueMismatch:
            return "zone_value_mismatch";
        case CoreErrorCode::LayoutNotAccepted:
            return "layout_not_accepted";
        case CoreErrorCode::BaselineRejected:
            return "baseline_rejected";
        case CoreErrorCode::BudgetNotPositive:
            return "budget_not_positive";
        case CoreErrorCode::TopKNotPositive:
            return "top_k_not_positive";
        case CoreErrorCode::FlawPenaltyInvalid:
            return "flaw_penalty_invalid";
        case CoreErrorCode::TimeLimitNotPositive:
            return "time_limit_not_positive";
        case CoreErrorCode::CalibrationSlotMissing:
            return "calibration_slot_missing";
        case CoreErrorCode::CalibrationRangeInvalid:
            return "calibration_range_invalid";
        case CoreErrorCode::ConstantRangeDeviation:
            return "constant_range_deviation";
        case CoreErrorCode::InternalInvariantViolation:
            return "internal_invariant_violation";
        case CoreErrorCode::LanguageSlotMismatch:
            return "language_slot_mismatch";
        case CoreErrorCode::CalibrationDomainMismatch:
            return "calibration_domain_mismatch";
        case CoreErrorCode::MonotonicClockMissing:
            return "monotonic_clock_missing";
    }
    return "internal_invariant_violation";
}

} // namespace clubmoss
