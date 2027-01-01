#include <doctest.h>

import std;
import probe.math;

TEST_SUITE("include-then-std") {

TEST_CASE("import std after doctest header") {
    CHECK(probe::add(1, 2) == 3);
    CHECK(std::string("abc").size() == 3);
}

}
