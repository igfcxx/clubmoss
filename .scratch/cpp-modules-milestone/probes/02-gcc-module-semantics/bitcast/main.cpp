import bitcast;

static_assert(bitcast::float_bits(1.0f) == 0x3f800000u);
static_assert(bitcast::bits<unsigned int>(1.0f) == 0x3f800000u);
static_assert(bitcast::bits<unsigned long long>(1.0) == 0x3ff0000000000000ull);

auto main() -> int { return bitcast::float_bits(2.0f) == 0x40000000u ? 0 : 1; }
