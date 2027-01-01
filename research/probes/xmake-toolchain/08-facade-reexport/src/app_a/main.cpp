import probe.facade;

#include <cstdio>

auto main() -> int {
    const probe::Item item{21};
    std::printf("item=%d doubled=%d\n", item.value, probe::doubled(item));
    return 0;
}
