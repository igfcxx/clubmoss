import winapi;

#ifdef MB_OK
#error MB_OK leaked through import
#endif
#ifdef NOMINMAX
#error NOMINMAX leaked through import
#endif

auto main() -> int {
    return winapi::process_id() != 0 && winapi::mb_ok_value() == 0 ? 0 : 1;
}
