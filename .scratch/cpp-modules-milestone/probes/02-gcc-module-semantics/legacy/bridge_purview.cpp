module bridge_purview;

auto read_plain(const legacy::Plain& value) noexcept -> int { return value.value; }
