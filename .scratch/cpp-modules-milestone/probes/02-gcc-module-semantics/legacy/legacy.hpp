#pragma once

#include <string>
#include <vector>

namespace legacy {
struct Record {
    std::vector<int> values{};
    std::string name{};
    auto operator==(const Record&) const -> bool = default;
};
inline auto legacy_helper() -> int { return 5; }
}
