export module ids;

namespace ids {
int interface_hidden() noexcept;
}

export namespace ids {
auto via_impl_hidden() noexcept -> int;
inline auto inline_via_interface_hidden() noexcept -> int { return interface_hidden(); }
auto via_anon() noexcept -> int;
auto via_static() noexcept -> int;
}
