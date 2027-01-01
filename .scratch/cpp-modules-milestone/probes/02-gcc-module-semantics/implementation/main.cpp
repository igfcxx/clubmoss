import ids;

auto main() -> int {
    return ids::via_impl_hidden() == 3 && ids::inline_via_interface_hidden() == 3
            && ids::via_anon() == 1 && ids::via_static() == 2 ? 0 : 1;
}
