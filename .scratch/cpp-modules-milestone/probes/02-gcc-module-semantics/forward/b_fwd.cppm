export module b_fwd;

export namespace fwd {
class Thing;
auto read(const Thing& thing) noexcept -> int;
}
