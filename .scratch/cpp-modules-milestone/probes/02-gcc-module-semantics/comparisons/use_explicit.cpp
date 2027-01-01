import beans;

auto main() -> int {
    return beans::Explicit{{1, 2}, "x"} == beans::Explicit{{1, 2}, "x"}
            && beans::Explicit{{1}, "x"} != beans::Explicit{{2}, "x"} ? 0 : 1;
}
