import probe.math;

#include <doctest.h>

TEST_SUITE("project-then-include") {

TEST_CASE("include doctest after importing a project module") {
    CHECK(probe::add(1, 2) == 3);
}

}
