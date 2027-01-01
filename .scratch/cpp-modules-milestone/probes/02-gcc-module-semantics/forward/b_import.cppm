export module b_import;

import a;

export namespace fwd {
auto read(const Thing& thing) noexcept -> int;
inline auto make_thing() noexcept -> Thing { return Thing{}; }
}
