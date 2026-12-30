#pragma once

// The work of capture_probe, apart from main(), so tests can run it with fake cameras.

#include "webcam_interface/capture_api.h"

#include <cstdint>
#include <string>
#include <vector>

// Arguments are UTF-8, without the program name. Returns the exit code.
[[nodiscard]] int run_probe(const std::vector<std::string>& arguments);

// Returns true only when the library confirmed that the capture is closed.
[[nodiscard]] bool close_capture(wc_capture*& capture);

struct ProcessUse {
    std::uint32_t handles{};
    std::uint64_t private_bytes{};
};

// What this process uses now. Zeros if the system does not say.
[[nodiscard]] ProcessUse process_use();
