#pragma once

#include <expected>

#include "core/calibration.hpp"
#include "core/config.hpp"
#include "core/corpus.hpp"
#include "core/errors.hpp"
#include "core/layout.hpp"
#include "core/types.hpp"

namespace clubmoss {

class Problem {
public:
    Problem(const Problem&) = default;
    Problem(Problem&&) noexcept = default;
    auto operator=(const Problem&) -> Problem& = default;
    auto operator=(Problem&&) noexcept -> Problem& = default;

    /// Validates features, layout, remaining configuration and the QWERTY baseline, then derives all tables.
    [[nodiscard]] static auto build(const BilingualFeatures& features, const ConfigDraft& config)
        -> std::expected<Problem, CoreError>;

    [[nodiscard]] auto config() const noexcept -> const Config& {
        return config_;
    }

    [[nodiscard]] auto corpus() const noexcept -> const BilingualCorpus& {
        return corpus_;
    }

    [[nodiscard]] auto tables() const noexcept -> const MetricTables& {
        return tables_;
    }

    [[nodiscard]] auto calibration_domain_id() const noexcept -> const CalibrationDomainId& {
        return calibration_domain_id_;
    }

private:
    Problem(Config config, BilingualCorpus corpus, MetricTables tables, CalibrationDomainId calibration_domain_id)
        noexcept;

    Config config_;
    BilingualCorpus corpus_;
    MetricTables tables_;
    CalibrationDomainId calibration_domain_id_;
};

/// Convenience wrapper for `Problem::build`.
[[nodiscard]] auto build_problem(const BilingualFeatures& features, const ConfigDraft& config)
    -> std::expected<Problem, CoreError>;

[[nodiscard]] auto compute_calibration_domain_id(
    const LayoutPlan& layout,
    const BilingualCorpus& corpus,
    const MetricParameters& metric,
    const CalibrationPolicy& policy = CALIBRATION_POLICY
) -> CalibrationDomainId;

} // namespace clubmoss
