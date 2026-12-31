#pragma once

// The work of capture_probe, apart from main(), so tests can run it with fake cameras.

#include "device_watch.hpp"
#include "webcam_interface/capture_api.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

// Arguments are UTF-8, without the program name. Returns the exit code.
[[nodiscard]] int run_probe(const std::vector<std::string>& arguments);

// Returns true only when the library confirmed that the session is closed and the capture is freed.
[[nodiscard]] bool close_capture(wc_capture*& capture);

struct ProcessUse {
    std::uint32_t handles{};
    std::uint64_t private_bytes{};
};

// What this process uses now. Zeros if the system does not say.
[[nodiscard]] ProcessUse process_use();

struct UseSample {
    double minute{}; // Since the start
    ProcessUse use;
};

// Compares the last 5 minutes with minutes 5 to 10, as test H7 in the project plan asks. Before that a
// program is still settling. Runs under 15 minutes are too short to judge.
struct UseVerdict {
    bool judged{};
    bool good{true};
    double megabytes_gained{}; // Between the averages
    double handles_gained{};   // From the average to the highest value at the end
};
[[nodiscard]] UseVerdict judge_use(std::span<const UseSample> samples);

// When a camera that was removed came back.
struct CameraReturn {
    std::chrono::steady_clock::time_point first;  // The earliest notice, usually about its USB device
    std::chrono::steady_clock::time_point camera; // The earliest notice about the camera itself
    bool complete{}; // Its USB device was reported too, or it has none
    bool steady{};   // Everything went and came exactly once
};

// Looks only at the notices about this one camera and its own USB device. Everything else is ignored, also
// the same model in another port. If the camera came more than once, the earliest time counts, so the
// result can only be too long. Null as long as it is not back.
[[nodiscard]] std::optional<CameraReturn> find_return(std::span<const DeviceEvent> events, const CameraLinks& links);
