export module bitcast;

import std;

export namespace bitcast {
inline constexpr auto float_bits(float value) noexcept -> std::uint32_t {
    return std::bit_cast<std::uint32_t>(value);
}
template <typename To, typename From>
constexpr auto bits(From value) noexcept -> To {
    return std::bit_cast<To>(value);
}
}
