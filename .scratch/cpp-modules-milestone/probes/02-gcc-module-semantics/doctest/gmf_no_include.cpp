// Expected to be rejected: import does not carry doctest's macros.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN

import testmod_gmf;

TEST_CASE("macros are not imported") {
    CHECK(testmod_gmf::approx_match(1.0, 1.0));
}
