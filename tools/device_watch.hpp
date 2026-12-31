#pragma once

// Notes when the system reports that cameras come and go. Independent of the library, so capture_probe
// can measure how long the library takes to list a camera again (test H5).

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

struct DeviceEvent {
    bool arrived{};    // Otherwise it was removed
    std::wstring link; // The system's name for it. May hold a serial number, so it is never printed
    std::chrono::steady_clock::time_point time;
};

// The system's names for exactly one camera, in the same spelling as in the events.
struct CameraLinks {
    std::vector<std::wstring> camera; // One for each kind of camera interface it offers
    std::wstring usb;                 // The USB device it is or is a part of. Empty if it is not on USB
};

class DeviceWatch {
public:
    virtual ~DeviceWatch() = default;
    // Everything since the watch began, oldest first. Empty if an event could not be noted.
    [[nodiscard]] virtual std::vector<DeviceEvent> events() const = 0;
    // Finds the connected camera with this wc_device.identity. Null unless it is exactly one and all of
    // its names are known.
    [[nodiscard]] virtual std::optional<CameraLinks> identify(std::span<const std::uint8_t> identity) const = 0;
};

// Only Windows for now.
[[nodiscard]] bool can_watch_devices();
// Null if the system refuses.
[[nodiscard]] std::unique_ptr<DeviceWatch> watch_devices();
