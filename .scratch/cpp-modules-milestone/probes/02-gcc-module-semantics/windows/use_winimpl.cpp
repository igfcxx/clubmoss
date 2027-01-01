import winimpl_good;

auto main() -> int { return process_id() != 0 ? 0 : 1; }
