// Expected to be rejected: an exported inline body exposes a TU-local helper.
export module bad_anonymous;

namespace {
inline auto hidden() noexcept -> int { return 1; }
}

export namespace bad_anonymous {
inline auto call() noexcept -> int { return hidden(); }
}
