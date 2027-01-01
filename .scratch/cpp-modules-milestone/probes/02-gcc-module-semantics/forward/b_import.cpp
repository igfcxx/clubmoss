module b_import;

import a;

namespace fwd {
auto read(const Thing& thing) noexcept -> int { return thing.value; }
}
