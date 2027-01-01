// Expected to be rejected: importing b_import does not export a's names.
import b_import;

auto main() -> int {
    fwd::Thing thing;
    return fwd::read(thing) == 7 ? 0 : 1;
}
