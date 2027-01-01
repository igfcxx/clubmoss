// Expected to be rejected: an import does not make legacy names visible.
import legacy_bridge;

auto main() -> int {
    legacy::Record record;
    return record.values.size() == 0 ? 0 : 1;
}
