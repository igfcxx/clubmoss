module core:impl;

import :api;
import :detail;

namespace core {
auto api() noexcept -> int { return detail::helper(); }
auto use_rng() noexcept -> int { detail::Rng rng; return rng.next(); }
}
