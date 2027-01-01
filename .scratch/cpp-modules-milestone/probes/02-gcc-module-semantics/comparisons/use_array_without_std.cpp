// Expected to be rejected: the defaulted == finds no operator== for std::array.
import beans;

auto main() -> int { return beans::Arr{} == beans::Arr{} ? 0 : 1; }
