module;

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <cstdlib>
#include <windows.h>

module winimpl_good;

import std;

auto process_id() noexcept -> unsigned long {
    std::vector<int> values{1, 2};
    return values.size() == 2 ? static_cast<unsigned long>(GetCurrentProcessId()) : 0;
}
