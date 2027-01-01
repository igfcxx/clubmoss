import probe.core;

#include <cstdio>

auto main() -> int {
    const probe::Item item{21};
    std::printf("app_a: item=%d doubled=%d version=%d\n", item.value, probe::doubled(item), probe::version());
    return 0;
}
