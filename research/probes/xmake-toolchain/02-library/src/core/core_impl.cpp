module probe.core;

namespace probe {

auto doubled(const Item& item) -> int {
    return item.value * 2;
}

auto version() -> int {
    return 2;
}

}
