#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace clubmoss {

struct Digest256 {
    std::array<std::uint8_t, 32> bytes{};

    [[nodiscard]] auto to_hex() const -> std::string;
    auto operator==(const Digest256&) const -> bool = default;
};

class Sha256 {
public:
    Sha256() noexcept;

    auto update(std::span<const std::uint8_t> bytes) noexcept -> void;
    auto update(std::string_view text) noexcept -> void;

    [[nodiscard]] auto finish() noexcept -> Digest256;

private:
    auto compress() noexcept -> void;

    std::array<std::uint32_t, 8> state_{};
    std::array<std::uint8_t, 64> buffer_{};
    std::size_t buffered_{0};
    std::uint64_t total_bytes_{0};
};

[[nodiscard]] auto sha256(std::span<const std::uint8_t> bytes) -> Digest256;
[[nodiscard]] auto sha256(std::string_view text) -> Digest256;

} // namespace clubmoss
