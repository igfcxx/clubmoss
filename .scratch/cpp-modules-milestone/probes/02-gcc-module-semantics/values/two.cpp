import values;

auto answer_b() -> const int* { return &values::ANSWER; }
auto const_b() -> const int* { return &values::CONST_ONLY; }
auto raw_b() -> const int* { return values::RAW_TABLE; }
auto std_b() -> const int* { return values::STD_TABLE.data(); }
auto func_b() -> int (*)(int, int) noexcept { return &values::add; }
