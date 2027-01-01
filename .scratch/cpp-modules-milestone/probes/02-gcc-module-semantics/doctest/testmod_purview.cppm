// Expected to be rejected: doctest includes standard headers in the purview.
#define DOCTEST_CONFIG_USE_STD_HEADERS
export module testmod_purview;

#include <doctest.h>
