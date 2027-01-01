export module probe.stdlib;

import std;

export namespace probe {

auto total(const std::vector<int>& values) -> int {
    int sum = 0;
    for (const int value : values) {
        sum += value;
    }
    return sum;
}

auto label() -> std::string {
    return "probe.stdlib";
}

}
