#pragma once

// The work of capture_probe, apart from main(), so tests can run it with fake cameras.

#include "webcam_interface/capture_api.h"

#include <cstdint>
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
