module ids;

namespace ids {
namespace {
auto anon_helper() noexcept -> int { return 1; }
}
auto static_helper() noexcept -> int { return 2; }
auto interface_hidden() noexcept -> int { return 3; }
auto via_impl_hidden() noexcept -> int { return interface_hidden(); }
auto via_anon() noexcept -> int { return anon_helper(); }
auto via_static() noexcept -> int { return static_helper(); }
}
