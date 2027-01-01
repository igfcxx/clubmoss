import exported;

auto main() -> int {
    std::vector<int> values = exported::make_vec();
    std::array<int, 2> pair{1, 2};
    return values.size() == 3 && pair.size() == 2 ? 0 : 1;
}
