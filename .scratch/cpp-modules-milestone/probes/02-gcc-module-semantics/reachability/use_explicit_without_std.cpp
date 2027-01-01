// Expected to be rejected: vector is not visible as a qualified name.
import stdexp;

auto main() -> int {
    std::vector<int> values = stdexp::make_vec();
    return static_cast<int>(values.size());
}
