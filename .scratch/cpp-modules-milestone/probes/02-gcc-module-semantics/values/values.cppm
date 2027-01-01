export module values;

import std;

export namespace values {
using uz = std::size_t;
enum class Kind : unsigned char { First = 1 };
inline constexpr int ANSWER = 42;
constexpr int CONST_ONLY = 43;
inline constexpr int RAW_TABLE[] = {3, 1, 4};
inline constexpr std::array<int, 3> STD_TABLE{3, 1, 4};
template <typename T> using Alias = std::vector<T>;
template <typename T> auto twice(T value) noexcept -> T { return value + value; }
template <std::size_t N>
struct Box {
    std::array<int, N> data{};
    auto operator==(const Box&) const -> bool = default;
    [[nodiscard]] auto get() const noexcept -> int { return data[0]; }
};
struct Base {
    int value{};
    auto operator==(const Base&) const -> bool = default;
};
struct Outer {
    using inner = Base;
    enum class Mode : unsigned char { On = 7 };
    inner base{};
    [[nodiscard]] auto mode() const noexcept -> Mode { return Mode::On; }
};
inline auto add(int a, int b) noexcept -> int { return a + b; }
}
