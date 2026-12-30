#include "webcam_interface/device_identity.hpp"

#include <algorithm>
#include <bit>

namespace webcam_interface {
namespace {

constexpr std::array<std::uint32_t, 64> kRound{
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
    0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
    0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
    0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U, 0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
    0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
    0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
    0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U};

// Takes the text byte by byte, so no copy and no allocation is needed.
class Sha256 {
public:
    void add(std::uint8_t byte) noexcept {
        block_[used_++] = byte;
        if (used_ == block_.size()) {
            mix();
            used_ = 0;
        }
    }

    [[nodiscard]] std::array<std::uint8_t, 32> finish(std::uint64_t bytes) noexcept {
        add(0x80U);
        while (used_ != 56U) {
            add(0U);
        }
        for (int shift = 56; shift >= 0; shift -= 8) {
            add(static_cast<std::uint8_t>((bytes * 8U) >> shift));
        }
        std::array<std::uint8_t, 32> result{};
        for (std::size_t i = 0; i < result.size(); ++i) {
            result[i] = static_cast<std::uint8_t>(state_[i / 4U] >> (24U - 8U * (i % 4U)));
        }
        return result;
    }

private:
    void mix() noexcept {
        std::array<std::uint32_t, 64> words{};
        for (std::size_t i = 0; i < 16U; ++i) {
            words[i] = std::uint32_t{block_[4U * i]} << 24U | std::uint32_t{block_[4U * i + 1U]} << 16U |
                std::uint32_t{block_[4U * i + 2U]} << 8U | std::uint32_t{block_[4U * i + 3U]};
        }
        for (std::size_t i = 16; i < words.size(); ++i) {
            const auto a = words[i - 15U];
            const auto b = words[i - 2U];
            words[i] = words[i - 16U] + words[i - 7U] + (std::rotr(a, 7) ^ std::rotr(a, 18) ^ (a >> 3U)) +
                (std::rotr(b, 17) ^ std::rotr(b, 19) ^ (b >> 10U));
        }
        auto v = state_;
        for (std::size_t i = 0; i < words.size(); ++i) {
            const auto first = v[7] + (std::rotr(v[4], 6) ^ std::rotr(v[4], 11) ^ std::rotr(v[4], 25)) +
                ((v[4] & v[5]) ^ (~v[4] & v[6])) + kRound[i] + words[i];
            const auto second = (std::rotr(v[0], 2) ^ std::rotr(v[0], 13) ^ std::rotr(v[0], 22)) +
                ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
            v = {first + second, v[0], v[1], v[2], v[3] + first, v[4], v[5], v[6]};
        }
        for (std::size_t i = 0; i < state_.size(); ++i) {
            state_[i] += v[i];
        }
    }

    std::array<std::uint32_t, 8> state_{0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
        0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U};
    std::array<std::uint8_t, 64> block_{};
    std::size_t used_{};
};

} // namespace

std::array<std::uint8_t, 32> sha256(std::span<const std::byte> data) noexcept {
    Sha256 hash;
    for (const auto byte : data) {
        hash.add(std::to_integer<std::uint8_t>(byte));
    }
    return hash.finish(data.size());
}

DeviceIdentity make_device_identity(std::span<const std::byte> path) noexcept {
    // The prefix keeps the result different from any other hash of the same path.
    constexpr char prefix[] = "webcam_interface device 1";
    Sha256 hash;
    for (const char letter : prefix) {
        hash.add(static_cast<std::uint8_t>(letter));
    }
    for (const auto byte : path) {
        hash.add(std::to_integer<std::uint8_t>(byte));
    }
    return hash.finish(sizeof(prefix) + path.size());
}

} // namespace webcam_interface
