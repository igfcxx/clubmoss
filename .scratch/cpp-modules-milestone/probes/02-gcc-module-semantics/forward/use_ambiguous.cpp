// Expected to be rejected: b_fwd::Thing is a distinct class from a::Thing.
import a;
import b_fwd;

auto main() -> int {
    fwd::Thing thing;
    return fwd::read(thing) == 7 ? 0 : 1;
}
