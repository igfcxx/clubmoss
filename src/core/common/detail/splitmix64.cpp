#include "core/common/detail/_splitmix64.hpp"

#include <cstdint>

namespace clubmoss::detail {

auto mix64(std::uint64_t value) noexcept -> std::uint64_t {
    value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
    return value ^ (value >> 31);
}

SplitMix64::SplitMix64(const std::uint64_t seed) noexcept : state_{seed} {}

auto SplitMix64::next() noexcept -> std::uint64_t {
    state_ += SPLITMIX64_GAMMA;
    return mix64(state_);
}

auto SplitMix64::below(const uz bound) noexcept -> uz {
    const auto divisor = static_cast<std::uint64_t>(bound);
    const std::uint64_t threshold = (0 - divisor) % divisor;
    for (;;) {
        const std::uint64_t value = next();
        if (value >= threshold) {
            return static_cast<uz>(value % divisor);
        }
    }
}

}
