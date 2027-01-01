module;

#define DOCTEST_CONFIG_USE_STD_HEADERS
#include <doctest.h>

module testimpl;

auto approx_equal(double a, double b) -> bool { return a == doctest::Approx(b); }
