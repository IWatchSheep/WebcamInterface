#pragma once

// Everything between the C interface and the capture sources: ids that are unique in the process,
// the joined device list, the camera permit, the held-frame limit and the cleanup thread.

#include "webcam_interface/capture_source.hpp"

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace webcam_interface {

inline constexpr std::uint32_t kMaxHeldFrames = 8;
inline constexpr std::uint32_t kMaxCaptures = 16;
inline constexpr std::size_t kSourceKinds = 3;

struct RuntimeConfig {
    std::function<std::unique_ptr<ICaptureSource>(SourceKind)> make_source;
    // Keeps the code loaded until the process ends. Returns an HRESULT. Called before any thread starts.
    std::function<std::int32_t()> pin_module;
    // Starts the cleanup thread. Tests replace it to inject a failure.
    std::function<void(std::function<void()>)> start_thread;
    std::uint64_t first_catalog_id{1};
    std::int64_t first_session_id{1};
};

struct RuntimeDevice {
    SourceKind kind{SourceKind::test_pattern};
    std::uint64_t device_id{};
    std::string name;
    DeviceIdentity identity{};
    IdentityKind identity_kind{};
};

struct RuntimeCatalog {
    SourceCatalogState state{SourceCatalogState::none};
    std::uint64_t catalog_id{};
    std::vector<RuntimeDevice> devices;
    SourceStatus status;
};

struct RuntimeSnapshot {
    std::optional<SourceKind> kind; // Nothing before the first start
    SourceSnapshot source;
    std::uint64_t frames_taken{};
    std::uint64_t frames_skipped{};
};

class CaptureRuntime;

// One immutable frame. It holds one of the process's frame places until it is destroyed.
class HeldFrame {
public:
    explicit HeldFrame(CaptureRuntime& runtime) noexcept : runtime_(runtime) {}
    HeldFrame(const HeldFrame&) = delete;
    HeldFrame& operator=(const HeldFrame&) = delete;
    ~HeldFrame();

    SourceFrame frame;

private:
    CaptureRuntime& runtime_;
};

struct TakeResult {
    std::unique_ptr<HeldFrame> frame; // Empty when there is no new frame
    bool too_many_frames{};
};

// Host calls on one capture are serialised by gate_. Lock order: gate_, then the runtime's
// registry, then the locks inside a source. Code holding a later lock never takes an earlier one.
class Capture {
public:
    explicit Capture(CaptureRuntime& runtime) noexcept : runtime_(runtime) {}
    Capture(const Capture&) = delete;
    Capture& operator=(const Capture&) = delete;

    [[nodiscard]] SourceStatus enumerate(bool include_cameras, std::uint64_t& catalog_id);
    [[nodiscard]] RuntimeCatalog catalog();
    [[nodiscard]] SourceStatus start(std::uint64_t catalog_id, std::uint64_t device_id,
        const SourceOptions& options, std::int64_t& session_id);
    void stop() noexcept;
    [[nodiscard]] RuntimeSnapshot snapshot();
    [[nodiscard]] TakeResult take_latest();
    [[nodiscard]] bool finished() noexcept;
    // For the cleanup thread, once a given-up capture has finished. Never waits for native work.
    [[nodiscard]] bool close() noexcept;

private:
    friend class CaptureRuntime;

    [[nodiscard]] ICaptureSource* source(SourceKind kind) const noexcept {
        return sources_[static_cast<std::size_t>(kind)].get();
    }
    ICaptureSource& require_source(SourceKind kind);
    [[nodiscard]] bool sources_finished() const noexcept;
    [[nodiscard]] RuntimeCatalog catalog_locked() const;
    void stop_locked() noexcept;

    CaptureRuntime& runtime_;
    std::mutex gate_;
    // Set under both gate_ and the registry, so holding either is enough to read it.
    std::array<std::unique_ptr<ICaptureSource>, kSourceKinds> sources_;
    std::uint64_t catalog_id_{};
    bool cameras_listed_{};
    SourceStatus pattern_problem_; // Why the pattern is missing from the current list
    std::optional<SourceKind> active_;
    std::int64_t last_sequence_{};
    std::uint64_t frames_taken_{};
    std::uint64_t frames_skipped_{};
    // Links given-up captures without allocating. Used only under the registry lock.
    Capture* next_retired_{};
    bool closing_{}; // Used only by the cleanup thread
};

// One per process, never destroyed: the cleanup thread and stuck captures may outlive main().
class CaptureRuntime {
public:
    explicit CaptureRuntime(RuntimeConfig config) : config_(std::move(config)),
        next_catalog_id_(config_.first_catalog_id), next_session_id_(config_.first_session_id) {}
    CaptureRuntime(const CaptureRuntime&) = delete;
    CaptureRuntime& operator=(const CaptureRuntime&) = delete;

    [[nodiscard]] SourceStatus create(Capture*& result);
    // Both ask the capture to stop. After success the pointer must not be used again.
    [[nodiscard]] bool try_destroy(Capture* capture) noexcept;
    void retire(Capture* capture) noexcept;
    [[nodiscard]] std::uint32_t retired_count() noexcept;

private:
    friend class Capture;
    friend class HeldFrame;

    // Who may list or use cameras. An operation number ties a completion to its own request.
    struct CameraPermit {
        Capture* owner{};
        std::uint64_t operation{};
        bool passing_on{}; // The source has not answered yet, so it may still look finished.
        bool blocked{};    // Until the process ends
    };

    [[nodiscard]] SourceStatus ensure_started();
    [[nodiscard]] SourceStatus acquire_cameras(Capture& capture, std::uint64_t& operation);
    void complete_cameras(const Capture& capture, std::uint64_t operation, bool accepted) noexcept;
    // Frees the permit if its owner's camera work has ended. The registry must be locked.
    void settle_cameras_locked() noexcept;
    [[nodiscard]] std::optional<std::uint64_t> next_catalog_id() noexcept;
    [[nodiscard]] std::optional<std::int64_t> next_session_id() noexcept;
    [[nodiscard]] bool reserve_frame() noexcept;
    void release_frame() noexcept { held_frames_.fetch_sub(1); }
    void clean_up_forever() noexcept;

    RuntimeConfig config_;
    std::mutex start_gate_;
    bool started_{};
    std::mutex registry_;
    std::condition_variable retired_changed_;
    Capture* retired_{};
    std::uint32_t retired_count_{};
    CameraPermit cameras_;
    std::atomic<std::uint32_t> captures_{};
    std::atomic<std::uint32_t> held_frames_{};
    std::atomic<std::uint64_t> next_catalog_id_;
    std::atomic<std::int64_t> next_session_id_;
};

} // namespace webcam_interface
