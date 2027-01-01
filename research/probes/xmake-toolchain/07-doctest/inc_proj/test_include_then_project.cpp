#include <doctest.h>

import probe.math;

TEST_SUITE("include-then-project") {

TEST_CASE("doctest macros work with an imported project module") {
    CHECK(probe::add(21, 21) == 42);
}

}
