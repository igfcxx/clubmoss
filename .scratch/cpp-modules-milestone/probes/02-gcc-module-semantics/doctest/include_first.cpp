#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

import math;

TEST_CASE("including doctest before importing a std-using module works") {
    CHECK_EQ(math::add(2, 3), 5);
}
