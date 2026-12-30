#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace webcam_interface {

using DeviceIdentity = std::array<std::uint8_t, 32>;

// What an identity is made from, and so how far it can be trusted. The values are those of the C interface.
enum class IdentityKind : std::uint32_t {
    unknown, // The identity is all 0
    device,  // The device's own serial number
    place    // The model and the port. The same model in the same port looks the same
};

[[nodiscard]] std::array<std::uint8_t, 32> sha256(std::span<const std::byte> data) noexcept;

// Recognises a device again without revealing what it was recognised by: a hash of that text.
[[nodiscard]] DeviceIdentity make_device_identity(std::span<const std::byte> text) noexcept;

} // namespace webcam_interface
