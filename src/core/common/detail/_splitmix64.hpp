#pragma once

#include <cstdint>

#include "core/types.hpp"

namespace clubmoss::detail {

inline constexpr std::uint64_t SPLITMIX64_GAMMA = 0x9E3779B97F4A7C15ULL;

[[nodiscard]] auto mix64(std::uint64_t value) noexcept -> std::uint64_t;

/// Deterministic SplitMix64 stream with rejection-sampled bounded draws.
class SplitMix64 {
public:
    explicit SplitMix64(std::uint64_t seed) noexcept;

    [[nodiscard]] auto next() noexcept -> std::uint64_t;

    /// @return A uniform value in `[0, bound)`; requires `bound > 0`.
    [[nodiscard]] auto below(uz bound) noexcept -> uz;

private:
    std::uint64_t state_;
};

}
