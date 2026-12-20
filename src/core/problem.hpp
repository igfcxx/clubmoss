#pragma once

#include <expected>

#include "core/calibration.hpp"
#include "core/config.hpp"
#include "core/corpus.hpp"
#include "core/errors.hpp"
#include "core/layout.hpp"
#include "core/types.hpp"

namespace clubmoss {

struct Problem {
    Config config;
    BilingualCorpus corpus;
    MetricTables tables;
    CalibrationDomainId calibration_domain_id;
};

/// Validates features, layout, remaining configuration and the QWERTY baseline, then derives all tables.
[[nodiscard]] auto build_problem(const BilingualFeatures& features, const ConfigDraft& config)
    -> std::expected<Problem, CoreError>;

[[nodiscard]] auto compute_calibration_domain_id(
    const LayoutPlan& layout,
    const BilingualCorpus& corpus,
    const MetricParameters& metric,
    const CalibrationPolicy& policy = CALIBRATION_POLICY
) -> CalibrationDomainId;

} // namespace clubmoss
