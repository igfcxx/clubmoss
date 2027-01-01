export module counter;

export namespace counter {
inline auto next() noexcept -> int {
    static int calls = 0;
    return ++calls;
}
}
