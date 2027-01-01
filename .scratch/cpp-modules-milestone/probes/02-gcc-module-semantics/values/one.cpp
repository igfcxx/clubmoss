import values;

auto answer_a() -> const int* { return &values::ANSWER; }
auto const_a() -> const int* { return &values::CONST_ONLY; }
auto raw_a() -> const int* { return values::RAW_TABLE; }
auto std_a() -> const int* { return values::STD_TABLE.data(); }
auto func_a() -> int (*)(int, int) noexcept { return &values::add; }
