import values;
import std;

auto answer_a() -> const int*;
auto answer_b() -> const int*;
auto const_a() -> const int*;
auto const_b() -> const int*;
auto raw_a() -> const int*;
auto raw_b() -> const int*;
auto std_a() -> const int*;
auto std_b() -> const int*;
auto func_a() -> int (*)(int, int) noexcept;
auto func_b() -> int (*)(int, int) noexcept;

auto main() -> int {
    values::Box<2> box{{4, 5}};
    values::Outer outer{};
    values::Alias<int> alias{1, 2, 3};
    values::Kind kind = values::Kind::First;
    const bool shared = answer_a() == answer_b() && const_a() == const_b()
            && raw_a() == raw_b() && std_a() == std_b() && func_a() == func_b();
    const bool usable = box == values::Box<2>{{4, 5}} && box.get() == 4
            && outer.base == values::Base{0} && outer.mode() == values::Outer::Mode::On
            && alias.size() == 3 && static_cast<int>(kind) == 1
            && values::STD_TABLE.size() == 3 && values::STD_TABLE[2] == 4
            && values::RAW_TABLE[1] == 1 && values::twice(6) == 12
            && values::add(2, 3) == 5;
    return shared && usable ? 0 : 1;
}
