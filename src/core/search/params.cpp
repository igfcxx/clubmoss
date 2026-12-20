#include "core/search.hpp"

#include <cmath>

namespace clubmoss {

auto validate_search_params(const SearchParams& params) -> std::expected<void, CoreError> {
    const auto error = [](const CoreErrorCode code, std::string field_path) -> CoreError {
        return CoreError{
            .category = CoreErrorCategory::InvalidSearchParams,
            .code = code,
            .context = ErrorContext{.field_path = std::move(field_path)},
        };
    };
    if (params.evaluation_budget == 0) {
        return std::unexpected(error(CoreErrorCode::BudgetNotPositive, "search.evaluation_budget"));
    }
    if (params.top_k == 0) {
        return std::unexpected(error(CoreErrorCode::TopKNotPositive, "search.top_k"));
    }
    if (not std::isfinite(params.flaw_penalty) or params.flaw_penalty < 0.0) {
        return std::unexpected(error(CoreErrorCode::FlawPenaltyInvalid, "search.flaw_penalty"));
    }
    if (params.time_limit_ms.has_value() and *params.time_limit_ms == 0) {
        return std::unexpected(error(CoreErrorCode::TimeLimitNotPositive, "search.time_limit_ms"));
    }
    return {};
}

} // namespace clubmoss
