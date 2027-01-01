#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

import testimpl;

TEST_CASE("a consumer with doctest's normal main completes the link") {
    CHECK(approx_equal(1.0, 1.0));
}
