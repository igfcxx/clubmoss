// Expected to be rejected when this implementation unit is compiled: without
// the <cstdlib> include first, these std names already have C linkage.
module;

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

module winimpl_bad;

import std;

auto process_id() noexcept -> unsigned long {
    std::vector<int> values{1, 2};
    return values.size() == 2 ? static_cast<unsigned long>(GetCurrentProcessId()) : 0;
}
