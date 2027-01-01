import winmix;

auto main() -> int { return winmix::process_id() != 0 ? 0 : 1; }
