module;

#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

export module winapi;

export namespace winapi {
inline auto process_id() noexcept -> unsigned long {
    return static_cast<unsigned long>(GetCurrentProcessId());
}
inline auto mb_ok_value() noexcept -> int { return MB_OK; }
}
