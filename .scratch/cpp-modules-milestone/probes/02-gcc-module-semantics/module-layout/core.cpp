module core;

import :detail;

namespace core {
auto from_primary() noexcept -> int { return detail::helper() + 1; }
}
