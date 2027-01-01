// An implementation partition: this is intentionally not export-able.
module leak:detail;

namespace leak::detail {
inline auto helper() noexcept -> int { return 5; }
}
