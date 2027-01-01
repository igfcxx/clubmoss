module;

#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
// winnt.h textually includes x86intrin.h inside extern "C", which reaches
// libstdc++ headers through mm_malloc.h. Establish these declarations with
// C++ linkage first, before importing the std module below.
#include <cstdlib>
#include <windows.h>

export module winmix;

import std;

export namespace winmix {
inline auto process_id() noexcept -> unsigned long {
    std::vector<int> values{1, 2};
    return values.size() == 2 ? static_cast<unsigned long>(GetCurrentProcessId()) : 0;
}
}
