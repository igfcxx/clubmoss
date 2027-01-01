#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

import testmod_gmf;

TEST_CASE("the consumer still includes doctest itself") {
    CHECK(testmod_gmf::approx_match(1.0, 1.0));
}
