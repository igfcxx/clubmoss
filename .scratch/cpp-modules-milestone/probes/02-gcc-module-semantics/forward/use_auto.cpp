import b_import;

auto main() -> int {
    auto thing = fwd::make_thing();
    return fwd::read(thing) == 7 ? 0 : 1;
}
