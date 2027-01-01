// The header is deliberately included in the purview: its declarations become
// attached to bridge_purview, not to the global module.
export module bridge_purview;

#include "plain.hpp"

export auto read_plain(const legacy::Plain& value) noexcept -> int;
