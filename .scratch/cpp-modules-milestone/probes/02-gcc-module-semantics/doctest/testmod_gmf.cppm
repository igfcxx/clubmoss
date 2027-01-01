module;

#define DOCTEST_CONFIG_USE_STD_HEADERS
#include <doctest.h>

export module testmod_gmf;

export namespace testmod_gmf {
inline auto approx_match(double a, double b) -> bool { return a == doctest::Approx(b); }
}
