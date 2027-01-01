module;

#include "legacy.hpp"

export module legacy_bridge;

import std;

export namespace legacy_bridge {
inline auto record_count(const legacy::Record& record) -> std::size_t {
    return record.values.size();
}
inline auto make_record() -> legacy::Record { return legacy::Record{{1, 2}, "x"}; }
}
