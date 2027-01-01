#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN

import plainmod;
#include <doctest.h>

TEST_CASE("importing a module without std does not block a later include") {
    CHECK_EQ(plainmath::add(2, 3), 5);
}
