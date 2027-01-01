import std;
import probe.stdlib;

auto main() -> int {
    const std::vector<int> values{1, 2, 3, 4};
    std::println("{} total={} label={}", "std_app", probe::total(values), probe::label());
    return 0;
}
