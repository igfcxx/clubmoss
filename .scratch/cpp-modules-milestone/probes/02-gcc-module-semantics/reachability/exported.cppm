export module exported;

export import std;

export namespace exported {
inline auto make_vec() -> std::vector<int> { return {1, 2, 3}; }
}
