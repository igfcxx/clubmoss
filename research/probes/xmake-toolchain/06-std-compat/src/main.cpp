import std.compat;

auto main() -> int {
    const std::vector<int> values{1, 2, 3};
    printf("compat_app: size=%zu first=%d\n", values.size(), values.front());
    return 0;
}
