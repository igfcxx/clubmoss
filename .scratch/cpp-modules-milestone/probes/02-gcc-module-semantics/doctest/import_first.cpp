// Expected to be rejected: math's non-exported import std makes std
// declarations reachable, then doctest textually includes their headers.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN

import math;
#include <doctest.h>

TEST_CASE("this ordering is rejected by GCC 16.2") {
    CHECK_EQ(math::add(2, 3), 5);
}
