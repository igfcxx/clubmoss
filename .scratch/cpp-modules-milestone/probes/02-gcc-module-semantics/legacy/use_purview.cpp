// Expected to be rejected: the header's global legacy::Plain is a different
// entity from bridge_purview's legacy::Plain.
#include "plain.hpp"

import bridge_purview;

auto main() -> int {
    legacy::Plain value{9};
    return read_plain(value) == 9 ? 0 : 1;
}
