export module stdexp;

import std;

export namespace stdexp {
inline constexpr std::array<int, 3> SPAN_DATA{4, 5, 6};
inline auto make_vec() -> std::vector<int> { return {1, 2, 3}; }
inline auto make_string() -> std::string { return "ledger"; }
inline auto make_optional(bool present) -> std::optional<int> { return present ? std::optional<int>{7} : std::nullopt; }
inline auto make_expected(bool ok) -> std::expected<int, int> { return ok ? std::expected<int, int>{9} : std::unexpected(5); }
inline auto make_span() -> std::span<const int> { return SPAN_DATA; }
inline auto make_pair() -> std::pair<int, std::string> { return {11, "pair"}; }
inline auto make_array() -> std::array<int, 3> { return {12, 13, 14}; }
inline auto make_path() -> std::filesystem::path { return "dir/file.txt"; }
inline auto make_time() -> std::chrono::steady_clock::time_point { return {}; }
struct Item {
    std::vector<int> values{};
    std::string name{};
    auto operator==(const Item&) const -> bool = default;
};
inline auto make_item() -> Item { return Item{{1, 2}, "x"}; }
}
