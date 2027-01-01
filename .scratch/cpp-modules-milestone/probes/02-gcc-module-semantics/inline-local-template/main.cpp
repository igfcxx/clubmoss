auto next_a() -> int;
auto next_b() -> int;

auto main() -> int {
    return next_a() == 1 && next_b() == 2 ? 0 : 1;
}
