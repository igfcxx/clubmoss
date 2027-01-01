import core;

auto main() -> int {
    return core::api() == 5 && core::use_rng() == 2 && core::from_primary() == 6 ? 0 : 1;
}
