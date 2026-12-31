#pragma once

// Shared by capture_probe and lifecycle_check.

#include "webcam_interface/capture_api.h"

#include <chrono>
#include <thread>

// wc_try_destroy proves that the camera session is over, but the library frees the capture, and ends the
// COM it kept started, a moment later on its own threads. This waits until everything this process gave
// up is really gone. Returns false if that was not so within the limit; then nothing is known about it.
[[nodiscard]] inline bool wait_until_freed(std::chrono::milliseconds limit) {
    const auto deadline = std::chrono::steady_clock::now() + limit;
    while (wc_retired_count() != 0) {
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    return true;
}
