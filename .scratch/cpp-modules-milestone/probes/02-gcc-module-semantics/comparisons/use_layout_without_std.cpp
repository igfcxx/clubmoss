// Expected to be rejected: the defaulted <=> finds no operator<=> for std::array.
import beans;

auto main() -> int { return beans::LayoutLike{} <=> beans::LayoutLike{} == 0 ? 0 : 1; }
