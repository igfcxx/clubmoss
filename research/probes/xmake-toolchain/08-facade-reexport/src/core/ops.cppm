export module probe.ops;

import probe.types;

export namespace probe {

auto doubled(const Item& item) -> int {
    return item.value * 2;
}

}
