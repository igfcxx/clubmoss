#pragma once

#include "core/config.hpp"
#include "core/corpus.hpp"
#include "core/layout.hpp"
#include "core/types.hpp"

namespace clubmoss::detail {

[[nodiscard]] auto raw_key_cost(
    const MetricParameters& metric,
    const CorpusProfile& profile,
    const Layout& layout
) noexcept -> fp;

[[nodiscard]] auto raw_dis_cost(
    const MetricTables& tables,
    const CorpusProfile& profile,
    const Layout& layout
) noexcept -> fp;

[[nodiscard]] auto raw_seq_cost(
    const MetricTables& tables,
    const CorpusProfile& profile,
    const Layout& layout
) noexcept -> fp;

} // namespace clubmoss::detail
