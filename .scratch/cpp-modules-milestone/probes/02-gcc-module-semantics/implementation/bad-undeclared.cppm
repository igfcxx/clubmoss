// Expected to be rejected: the inline body only sees declarations in its TU.
export module bad_undeclared;

export namespace bad_undeclared {
inline auto call() noexcept -> int { return defined_only_in_impl(); }
}
