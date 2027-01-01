export module leak;

import :detail;

export namespace leak {
inline auto call() noexcept -> int { return detail::helper(); }
}
