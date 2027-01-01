import helpers;

auto main() -> int {
    const helpers::Item a{{1, 2}, "x"};
    const helpers::Item b{{1, 2}, "x"};
    const helpers::Item c{{3}, "x"};
    return helpers::same(a, b) && !helpers::same(a, c) ? 0 : 1;
}
