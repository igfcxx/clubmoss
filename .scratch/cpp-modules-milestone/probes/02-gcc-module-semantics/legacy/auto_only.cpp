import legacy_bridge;

auto main() -> int {
    auto record = legacy_bridge::make_record();
    return legacy_bridge::record_count(record) == 2 ? 0 : 1;
}
