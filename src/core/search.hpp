#pragma once

#include <cstdint>
#include <expected>
#include <optional>

#include "core/errors.hpp"
#include "core/types.hpp"

namespace clubmoss {

inline constexpr std::uint64_t DEFAULT_SEED = 0;
inline constexpr uz DEFAULT_EVALUATION_BUDGET = 4800;
inline constexpr uz DEFAULT_TOP_K = 5;
inline constexpr fp DEFAULT_FLAW_PENALTY = 0.01;

/// Public CLI search request. Fields are plain values; every public entry validates before use.
struct SearchParams {
    std::uint64_t seed{0};
    uz evaluation_budget{4800};
    uz top_k{5};
    fp flaw_penalty{0.01};
    std::optional<std::uint64_t> time_limit_ms{};
};

/// Semantic validation shared by CLI and core search entry points.
[[nodiscard]] auto validate_search_params(const SearchParams& params) -> std::expected<void, CoreError>;

} // namespace clubmoss
