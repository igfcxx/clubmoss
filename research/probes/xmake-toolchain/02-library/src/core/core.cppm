export module probe.core;

export namespace probe {

struct Item {
    int value;
    int extra = 8;
};

auto doubled(const Item& item) -> int;
auto version() -> int;

}
