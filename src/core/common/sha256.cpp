#include "core/digest.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "core/calibration.hpp"

namespace clubmoss {

namespace {

constexpr std::array<std::uint32_t, 64> ROUND_CONSTANTS{
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
    0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
    0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
    0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U, 0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
    0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
    0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
    0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U,
};

constexpr std::array<std::uint32_t, 8> INITIAL_STATE{
    0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
    0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U,
};

auto load_be32(const std::uint8_t* bytes) noexcept -> std::uint32_t {
    return (static_cast<std::uint32_t>(bytes[0]) << 24U) | (static_cast<std::uint32_t>(bytes[1]) << 16U)
           | (static_cast<std::uint32_t>(bytes[2]) << 8U) | static_cast<std::uint32_t>(bytes[3]);
}

auto store_be32(std::uint8_t* bytes, const std::uint32_t value) noexcept -> void {
    bytes[0] = static_cast<std::uint8_t>(value >> 24U);
    bytes[1] = static_cast<std::uint8_t>(value >> 16U);
    bytes[2] = static_cast<std::uint8_t>(value >> 8U);
    bytes[3] = static_cast<std::uint8_t>(value);
}

} // anonymous namespace

Sha256::Sha256() noexcept : state_{INITIAL_STATE} {}

auto Sha256::update(const std::span<const std::uint8_t> bytes) noexcept -> void {
    total_bytes_ += bytes.size();
    uz offset = 0;
    if (buffered_ > 0) {
        const uz take = buffered_ + bytes.size() <= 64 ? bytes.size() : 64 - buffered_;
        for (uz i = 0; i < take; ++i) {
            buffer_[buffered_ + i] = bytes[i];
        }
        buffered_ += take;
        offset = take;
        if (buffered_ == 64) {
            compress();
            buffered_ = 0;
        }
    }
    while (offset + 64 <= bytes.size()) {
        for (uz i = 0; i < 64; ++i) {
            buffer_[i] = bytes[offset + i];
        }
        compress();
        offset += 64;
    }
    while (offset < bytes.size()) {
        buffer_[buffered_++] = bytes[offset++];
    }
}

auto Sha256::update(const std::string_view text) noexcept -> void {
    update(std::span<const std::uint8_t>{
        reinterpret_cast<const std::uint8_t*>(text.data()),
        text.size(),
    });
}

auto Sha256::compress() noexcept -> void {
    std::array<std::uint32_t, 64> schedule{};
    for (uz i = 0; i < 16; ++i) {
        schedule[i] = load_be32(buffer_.data() + i * 4);
    }
    for (uz i = 16; i < 64; ++i) {
        const std::uint32_t s0 = std::rotr(schedule[i - 15], 7) ^ std::rotr(schedule[i - 15], 18)
                                 ^ (schedule[i - 15] >> 3U);
        const std::uint32_t s1 = std::rotr(schedule[i - 2], 17) ^ std::rotr(schedule[i - 2], 19)
                                 ^ (schedule[i - 2] >> 10U);
        schedule[i] = schedule[i - 16] + s0 + schedule[i - 7] + s1;
    }

    std::uint32_t a = state_[0];
    std::uint32_t b = state_[1];
    std::uint32_t c = state_[2];
    std::uint32_t d = state_[3];
    std::uint32_t e = state_[4];
    std::uint32_t f = state_[5];
    std::uint32_t g = state_[6];
    std::uint32_t h = state_[7];
    for (uz i = 0; i < 64; ++i) {
        const std::uint32_t sigma1 = std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25);
        const std::uint32_t choose = (e & f) ^ (~e & g);
        const std::uint32_t temp1 = h + sigma1 + choose + ROUND_CONSTANTS[i] + schedule[i];
        const std::uint32_t sigma0 = std::rotr(a, 2) ^ std::rotr(a, 13) ^ std::rotr(a, 22);
        const std::uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
        const std::uint32_t temp2 = sigma0 + majority;
        h = g;
        g = f;
        f = e;
        e = d + temp1;
        d = c;
        c = b;
        b = a;
        a = temp1 + temp2;
    }
    state_[0] += a;
    state_[1] += b;
    state_[2] += c;
    state_[3] += d;
    state_[4] += e;
    state_[5] += f;
    state_[6] += g;
    state_[7] += h;
}

auto Sha256::finish() noexcept -> Digest256 {
    const std::uint64_t total_bits = total_bytes_ * 8U;
    buffer_[buffered_++] = 0x80U;
    if (buffered_ > 56) {
        while (buffered_ < 64) {
            buffer_[buffered_++] = 0;
        }
        compress();
        buffered_ = 0;
    }
    while (buffered_ < 56) {
        buffer_[buffered_++] = 0;
    }
    store_be32(buffer_.data() + 56, static_cast<std::uint32_t>(total_bits >> 32U));
    store_be32(buffer_.data() + 60, static_cast<std::uint32_t>(total_bits));
    compress();
    buffered_ = 0;

    Digest256 digest;
    for (uz i = 0; i < 8; ++i) {
        store_be32(digest.bytes.data() + i * 4, state_[i]);
    }
    return digest;
}

auto Digest256::to_hex() const -> std::string {
    constexpr std::string_view digits = "0123456789abcdef";
    std::string text;
    text.resize(bytes.size() * 2);
    for (uz i = 0; i < bytes.size(); ++i) {
        text[i * 2] = digits[bytes[i] >> 4U];
        text[i * 2 + 1] = digits[bytes[i] & 0x0FU];
    }
    return text;
}

auto sha256(const std::span<const std::uint8_t> bytes) -> Digest256 {
    Sha256 hasher;
    hasher.update(bytes);
    return hasher.finish();
}

auto sha256(const std::string_view text) -> Digest256 {
    Sha256 hasher;
    hasher.update(text);
    return hasher.finish();
}

auto CalibrationDomainId::to_hex() const -> std::string {
    return value.to_hex();
}

} // namespace clubmoss
