#pragma once

// The only part of the viewer that calls the C interface. It has no Qt types.
// One background worker makes every call, so the window thread never waits for the library.

#include "webcam_interface/capture_api.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace viewer {

using Identity = std::array<std::uint8_t, WC_IDENTITY_BYTES>;

struct Device {
    wc_device_kind kind{WC_DEVICE_NONE};
    std::string name;
    Identity identity{}; // All 0 means unknown
};

struct Options {
    std::uint32_t matrix{WC_MATRIX_AUTO};
    std::uint32_t range{WC_RANGE_AUTO};
    bool assume_progressive{};
};

struct Problem {
    wc_result code{WC_OK};
    std::int32_t native_code{};
    std::string message; // With WC_OK: the step a slow stop is waiting for

    [[nodiscard]] bool operator==(const Problem&) const = default;
};

struct ReleaseFrame {
    void operator()(wc_frame* frame) const noexcept { wc_frame_release(frame); }
};
using FrameHandle = std::unique_ptr<wc_frame, ReleaseFrame>;

// Gives the frame back to the library when the last user lets go of it.
class Picture {
public:
    explicit Picture(FrameHandle frame) noexcept : frame_(std::move(frame)) {}

    wc_frame_info info{};
    const std::uint8_t* pixels{};

private:
    FrameHandle frame_;
};

enum class ListState { none, listing, ready, failed };
enum class Phase { idle, starting, running, stopping, failed };

// Everything the window shows. Always the newest state, never a queue.
struct Update {
    ListState list_state{ListState::none};
    std::uint64_t list_number{}; // Changes with every finished list
    std::vector<Device> devices;
    Problem list_problem; // With ListState::ready only a warning

    Phase phase{Phase::idle};
    Problem problem;
    bool stale{};
    std::optional<wc_format> format;
    double frames_per_second{}; // 0 until it is known
    std::int64_t frame_age_ns{-1};
    std::uint64_t frames_skipped{};
    std::shared_ptr<const Picture> picture; // Only when there is a new one
};

class CaptureSession {
public:
    // "changed" is called on the worker when there is something to take. It must return at once
    // and is not called again before the next take(). After begin_close() it is never called.
    explicit CaptureSession(std::function<void()> changed);
    CaptureSession(const CaptureSession&) = delete;
    CaptureSession& operator=(const CaptureSession&) = delete;
    ~CaptureSession();

    // None of these wait for the library.
    void refresh();
    void start(const Identity& device, const Options& options);
    // After this returns, take() gives no picture from before.
    void stop();
    [[nodiscard]] Update take();
    void begin_close();

    // Waits at most this long. Afterwards a stuck worker is left behind, which is safe at exit.
    bool finish_close(std::chrono::milliseconds limit = std::chrono::milliseconds{2000});

private:
    struct Shared;
    static void work(const std::shared_ptr<Shared>& shared);
    static void report(Shared& shared, const char* reason) noexcept;

    std::shared_ptr<Shared> shared_; // Also held by the worker, which may outlive this object
    std::thread worker_;
};

} // namespace viewer
