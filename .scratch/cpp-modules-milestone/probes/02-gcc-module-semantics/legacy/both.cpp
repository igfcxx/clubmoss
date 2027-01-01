#include "legacy.hpp"

import legacy_bridge;

auto main() -> int {
    legacy::Record record = legacy_bridge::make_record();
    legacy::Record copy = record;
    return legacy_bridge::record_count(record) == 2 && record == copy ? 0 : 1;
}
