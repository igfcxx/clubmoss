#include <windows.h>

import winapi;

auto main() -> int {
    DWORD pid = GetCurrentProcessId();
    return pid == winapi::process_id() ? 0 : 1;
}
