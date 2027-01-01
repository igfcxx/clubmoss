export module probe.math;

import std;

export namespace probe {

auto add(int left, int right) -> int {
    return left + right;
}

auto label() -> std::string {
    return "probe.math";
}

}
