export module probe.core:ops;

import :types;

export namespace probe {

auto doubled(const Item& item) -> int {
    return item.value * 2;
}

}
