// Expected to be rejected: the defaulted == finds no operator== for std::optional.
import beans;

auto main() -> int { return beans::Opt{} == beans::Opt{} ? 0 : 1; }
