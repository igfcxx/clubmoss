import beans;
import std;

auto main() -> int {
    return beans::Arr{} == beans::Arr{} && beans::Opt{} == beans::Opt{}
            && (beans::LayoutLike{} <=> beans::LayoutLike{}) == 0 ? 0 : 1;
}
