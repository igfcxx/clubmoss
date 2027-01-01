export module beans;

import std;

export namespace beans {
struct Primitive {
    int x{};
    auto operator==(const Primitive&) const -> bool = default;
};
struct Arr {
    std::array<int, 3> xs{};
    auto operator==(const Arr&) const -> bool = default;
};
struct Opt {
    std::optional<int> x{};
    auto operator==(const Opt&) const -> bool = default;
};
struct Str {
    std::string s{};
    auto operator==(const Str&) const -> bool = default;
};
struct LayoutLike {
    std::array<int, 3> xs{};
    auto operator<=>(const LayoutLike&) const -> std::strong_ordering = default;
};
struct Explicit {
    std::vector<int> values{};
    std::string name{};
    [[nodiscard]] auto operator==(const Explicit& other) const -> bool {
        return values == other.values && name == other.name;
    }
};
inline auto same_string(const Str& a, const Str& b) -> bool { return a == b; }
}
