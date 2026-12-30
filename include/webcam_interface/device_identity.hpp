#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace webcam_interface {

using DeviceIdentity = std::array<std::uint8_t, 32>;

[[nodiscard]] std::array<std::uint8_t, 32> sha256(std::span<const std::byte> data) noexcept;

// Recognises a device again without telling its system path: a hash of that path.
[[nodiscard]] DeviceIdentity make_device_identity(std::span<const std::byte> path) noexcept;

} // namespace webcam_interface
