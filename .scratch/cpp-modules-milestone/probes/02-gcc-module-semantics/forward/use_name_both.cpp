import a;
import b_import;

auto main() -> int {
    fwd::Thing thing;
    return fwd::read(thing) == 7 ? 0 : 1;
}
