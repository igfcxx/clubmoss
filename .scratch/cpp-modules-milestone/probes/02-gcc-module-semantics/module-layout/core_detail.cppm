module core:detail;

namespace core::detail {
inline auto helper() noexcept -> int { return 5; }
struct Rng {
    int state{1};
    auto next() noexcept -> int { return ++state; }
};
}
