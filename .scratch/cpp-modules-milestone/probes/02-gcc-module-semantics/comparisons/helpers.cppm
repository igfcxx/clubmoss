export module helpers;

import std;

export namespace helpers {
struct Item {
    std::vector<int> values{};
    std::string name{};
    auto operator==(const Item&) const -> bool = default;
};
inline auto same(const Item& a, const Item& b) -> bool { return a == b; }
}
