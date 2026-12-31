#pragma once

// Notes when the system reports that cameras come and go. Independent of the library, so capture_probe
// can measure how long the library takes to list a camera again (test H5).

#include <chrono>
#include <memory>
#include <string>
#include <vector>

struct DeviceEvent {
    bool arrived{}; // Otherwise it was removed
    bool camera{};  // Otherwise the USB device that holds a camera or something else
    std::string link; // The system's name for it. May hold a serial number, so it is never printed
    std::chrono::steady_clock::time_point time;
};

class DeviceWatch {
public:
    virtual ~DeviceWatch() = default;
    // Everything since the watch began, oldest first. Empty if an event could not be noted.
    [[nodiscard]] virtual std::vector<DeviceEvent> events() const = 0;
};

// Only Windows for now.
[[nodiscard]] bool can_watch_devices();
// Null if the system refuses.
[[nodiscard]] std::unique_ptr<DeviceWatch> watch_devices();
