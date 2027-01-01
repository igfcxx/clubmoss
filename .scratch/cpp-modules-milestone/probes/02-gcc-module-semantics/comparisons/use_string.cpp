import beans;

auto main() -> int {
    return beans::Str{"x"} == beans::Str{"x"}
            && beans::same_string(beans::Str{"y"}, beans::Str{"y"}) ? 0 : 1;
}
