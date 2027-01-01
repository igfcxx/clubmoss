module probe.core:ops;

import :types;

namespace probe {

auto doubled(const Item& item) -> int {
    return item.value * 2;
}

}
