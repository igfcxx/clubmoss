// Expected to be rejected: windows.h's declarations cannot be attached to
// this named module's purview.
export module winapi_purview;

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

export namespace winapi_purview {
inline auto process_id() noexcept -> unsigned long {
    return static_cast<unsigned long>(GetCurrentProcessId());
}
}
