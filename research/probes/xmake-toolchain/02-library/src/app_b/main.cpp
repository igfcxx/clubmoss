import probe.core;

#include <cstdio>

auto main() -> int {
    const probe::Item item{5};
    std::printf("app_b: item=%d doubled=%d version=%d\n", item.value, probe::doubled(item), probe::version());
    return 0;
}
