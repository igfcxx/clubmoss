export module template_counter;

export namespace template_counter {
template <typename T>
inline auto next() noexcept -> int {
    static int calls = 0;
    return ++calls;
}
}
