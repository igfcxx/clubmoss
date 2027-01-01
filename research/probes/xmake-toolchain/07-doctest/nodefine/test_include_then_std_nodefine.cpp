#include <doctest.h>

import std;
import probe.math;

TEST_SUITE("nodefine-include-then-std") {

TEST_CASE("doctest without DOCTEST_CONFIG_USE_STD_HEADERS and import std") {
    CHECK(probe::add(1, 2) == 3);
    CHECK(std::string("abc").size() == 3);
}

}
