#pragma once

// Fake cameras and fake sources for the runtime and C interface tests. Nothing here uses a device.

#include "backend_test_support.hpp"
#include "capture_runtime.hpp"
#include "webcam_capture_source.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace backend_test {

enum class Stage { none, listing, preparing, opening, reading, flushing, releasing, closing, shutting_down, giving_back };

// What the test pattern does when it is asked to list itself.
enum class PatternAnswer { accept, refuse, fail_to_allocate };

struct CameraScript {
    std::atomic<Stage> hang_at{Stage::none};
    Hold hold;
    std::atomic<bool> available{true};
    std::atomic<bool> listing_cleanup_fails{};
    std::atomic<std::int32_t> listing_error{};
    std::atomic<std::int32_t> opening_error{};
    std::atomic<std::int32_t> reading_error{};
    std::atomic<int> frames{3};
    std::atomic<int> frame_interval_ms{};
    // An unplugged camera fails its reads and leaves the list. It returns after some listings.
    std::atomic<int> unplug_after_frames{}; // 0 means never
    std::atomic<int> listings_until_return{};
    std::atomic<bool> refuse_before_return{}; // The last listing before the return fails
    std::atomic<int> listings_of_stranger{}; // First another camera with the same name comes instead
    std::atomic<IdentityKind> identity_kind{IdentityKind::device};
    std::atomic<bool> unplugged{};
    std::atomic<int> opened{};
    std::atomic<int> closed{};
    std::atomic<int> last_opened{}; // 1 or 2
    std::atomic<int> prepared{};    // What the platform keeps between sessions, and gives back later
    std::atomic<int> given_back{};
    std::atomic<PatternAnswer> pattern{PatternAnswer::accept};
    std::string name{"Fake camera"};
    std::string second_name; // Empty means the same name

    void reach(Stage stage) {
        if (hang_at.load() == stage) {
            hold.wait();
        }
    }
};

class ScriptedSession final : public NativeCaptureSession {
public:
    explicit ScriptedSession(std::shared_ptr<CameraScript> script) : script_(std::move(script)) {}

    NativeStatus initialize(
        std::shared_ptr<CaptureCallbacks> callbacks, const std::function<bool()>&) override {
        script_->reach(Stage::opening);
        if (const auto code = script_->opening_error.load(); code != 0) {
            return NativeStatus::failure(code, "Injected opening failure.");
        }
        callbacks_ = std::move(callbacks);
        created_ = true;
        return NativeStatus::success();
    }
    [[nodiscard]] std::uint32_t video_stream_index() const noexcept override { return 0; }
    [[nodiscard]] std::optional<MonotonicClock::duration> nominal_frame_period() const noexcept override {
        return std::nullopt;
    }
    std::int32_t read_sample() noexcept override {
        script_->reach(Stage::reading);
        const auto now = MonotonicClock::now();
        if (const auto limit = script_->unplug_after_frames.load(); limit != 0 && sent_ >= limit) {
            script_->unplug_after_frames = 0;
            script_->unplugged = true;
            script_->reading_error = static_cast<std::int32_t>(0xC00D3EA2U);
        }
        if (const auto code = script_->reading_error.load(); code != 0) {
            callbacks_->begin_read(code, 0, 0, false, now).complete_read({code, 0, 0, now, {}, {}});
        } else if (sent_ < script_->frames.load()) {
            ++sent_;
            std::this_thread::sleep_for(std::chrono::milliseconds(script_->frame_interval_ms.load()));
            const auto value = static_cast<std::byte>(sent_);
            const auto received = MonotonicClock::now();
            callbacks_->begin_read(0, 0, 0, true, received).complete_read(
                {0, 0, 0, received, RgbaFrame{1, 1, {value, value, value, std::byte{0xFF}}}, {}});
        }
        return 0; // Otherwise the read stays open until the flush.
    }
    std::int32_t flush() noexcept override {
        script_->reach(Stage::flushing);
        callbacks_->begin_flush().complete_flush(kAllStreams);
        return 0;
    }
    NativeStatus revalidate_current_media_type() override { return NativeStatus::success(); }
    [[nodiscard]] bool reader_was_created() const noexcept override { return created_; }
    void release_reader_and_callback_references() noexcept override { script_->reach(Stage::releasing); }
    [[nodiscard]] bool source_was_created() const noexcept override { return created_; }
    NativeStatus shutdown_source_once() noexcept override {
        script_->reach(Stage::closing);
        ++script_->closed;
        return NativeStatus::success();
    }
    NativeStatus finish_media_foundation() noexcept override {
        script_->reach(Stage::shutting_down);
        return NativeStatus::success();
    }
    [[nodiscard]] bool owner_must_remain_alive() const noexcept override { return false; }

private:
    std::shared_ptr<CameraScript> script_;
    std::shared_ptr<CaptureCallbacks> callbacks_;
    bool created_{};
    int sent_{};
};

class ScriptedLasting final : public ThreadRuntime {
public:
    explicit ScriptedLasting(std::shared_ptr<CameraScript> script) : script_(std::move(script)) {
        ++script_->prepared;
    }
    ~ScriptedLasting() override {
        script_->reach(Stage::giving_back);
        ++script_->given_back;
    }

private:
    std::shared_ptr<CameraScript> script_;
};

class ScriptedPlatform final : public BackendPlatform {
public:
    explicit ScriptedPlatform(std::shared_ptr<CameraScript> script) : script_(std::move(script)) {}

    [[nodiscard]] NativeDevice device(const std::string& name, const std::wstring& link) const {
        const auto kind = script_->identity_kind.load();
        return {name, link, kind == IdentityKind::unknown ? DeviceIdentity{}
            : make_device_identity(std::as_bytes(std::span{link})), kind};
    }

    [[nodiscard]] NativeStatus availability() const noexcept override {
        NativeStatus status;
        status.succeeded = script_->available.load();
        return status;
    }
    BackendResult<std::vector<NativeDevice>> enumerate_video_devices() override {
        script_->reach(Stage::listing);
        if (script_->listing_cleanup_fails.load()) {
            return {std::nullopt, NativeStatus::cleanup_pending(-5, "Injected MFShutdown failure.")};
        }
        if (const auto code = script_->listing_error.load(); code != 0) {
            return {std::nullopt, NativeStatus::failure(code, "Injected listing failure.")};
        }
        if (script_->unplugged.load()) {
            if (script_->listings_until_return.load() != 0) {
                if (--script_->listings_until_return == 0 && script_->refuse_before_return.load()) {
                    return {std::nullopt, NativeStatus::failure(-13, "Injected refusal.")};
                }
                return {std::vector<NativeDevice>{}, NativeStatus::success()};
            }
            if (script_->listings_of_stranger.load() != 0) {
                --script_->listings_of_stranger;
                return {std::vector{device(script_->name, L"stranger")}, NativeStatus::success()};
            }
            script_->unplugged = false;
            script_->reading_error = 0;
        }
        return {std::vector{device(script_->name, L"one"),
                    device(script_->second_name.empty() ? script_->name : script_->second_name, L"two")},
            NativeStatus::success()};
    }
    [[nodiscard]] std::unique_ptr<ThreadRuntime> prepare_thread(const NativeDevice&, NativeStatus&) override {
        script_->reach(Stage::preparing);
        return std::make_unique<ScriptedLasting>(script_);
    }
    [[nodiscard]] std::unique_ptr<NativeCaptureSession> create_session(
        const NativeDevice& device, const CaptureOptions&, NativeStatus& status) override {
        ++script_->opened;
        script_->last_opened = device.symbolic_link == L"one" ? 1 : 2;
        status = NativeStatus::success();
        return std::make_unique<ScriptedSession>(script_);
    }

private:
    std::shared_ptr<CameraScript> script_;
};

// The real test pattern, except that its listing can be refused.
class ScriptedPattern final : public ICaptureSource {
public:
    explicit ScriptedPattern(std::shared_ptr<CameraScript> script) : script_(std::move(script)) {}
    [[nodiscard]] SourceKind kind() const noexcept override { return real_->kind(); }
    [[nodiscard]] SourceStatus enumerate(std::uint64_t id) override {
        switch (script_->pattern.load()) {
        case PatternAnswer::accept: break;
        case PatternAnswer::refuse: return {SourceError::capture_failed, -9, "Injected pattern refusal."};
        case PatternAnswer::fail_to_allocate: throw std::bad_alloc{};
        }
        return real_->enumerate(id);
    }
    [[nodiscard]] SourceCatalog catalog() const override { return real_->catalog(); }
    [[nodiscard]] SourceStatus start(std::uint64_t catalog, std::uint64_t device,
        const SourceOptions& options, std::int64_t session) override {
        return real_->start(catalog, device, options, session);
    }
    void stop() noexcept override { real_->stop(); }
    [[nodiscard]] SourceSnapshot snapshot() const override { return real_->snapshot(); }
    [[nodiscard]] std::optional<SourceFrame> take_latest() override { return real_->take_latest(); }
    [[nodiscard]] bool finished() const noexcept override { return real_->finished(); }
    [[nodiscard]] bool permanently_failed() const noexcept override { return real_->permanently_failed(); }
    [[nodiscard]] bool close() noexcept override { return real_->close(); }

private:
    std::shared_ptr<CameraScript> script_;
    std::unique_ptr<ICaptureSource> real_{make_test_pattern_source()};
};

// Real services over the scripted camera and the real test pattern.
inline RuntimeConfig scripted_config(std::shared_ptr<CameraScript> script) {
    RuntimeConfig config;
    config.make_source = [script](SourceKind kind) -> std::unique_ptr<ICaptureSource> {
        if (kind == SourceKind::camera) {
            return make_service_source(kind, std::make_shared<ScriptedPlatform>(script));
        }
        return std::make_unique<ScriptedPattern>(script);
    };
    config.pin_module = []() { return 0; };
    config.start_thread = [](std::function<void()> work) { std::thread(std::move(work)).detach(); };
    return config;
}

// Like the real one, a test runtime is never destroyed, because its cleanup thread keeps using it.
inline CaptureRuntime& new_runtime(RuntimeConfig config) { return *new CaptureRuntime(std::move(config)); }

inline Capture* new_capture(CaptureRuntime& runtime) {
    Capture* result{};
    CHECK(runtime.create(result));
    CHECK(result != nullptr);
    return result;
}

inline RuntimeCatalog list(Capture& capture, bool cameras) {
    std::uint64_t id{};
    const auto accepted = capture.enumerate(cameras, id);
    CHECK(accepted);
    wait_until([&capture]() { return capture.catalog().state != SourceCatalogState::in_progress; },
        "Listing did not finish.");
    auto result = capture.catalog();
    CHECK_EQ(result.catalog_id, id);
    return result;
}

inline std::int64_t start(Capture& capture, const RuntimeCatalog& catalog, std::size_t index) {
    std::int64_t session{};
    const auto accepted = capture.start(catalog.catalog_id, catalog.devices.at(index).device_id, {}, session);
    CHECK(accepted);
    return session;
}

inline void stop_and_wait(Capture& capture) {
    capture.stop();
    wait_until([&capture]() { return capture.finished(); }, "The capture did not finish.");
}

inline std::unique_ptr<HeldFrame> wait_for_frame(Capture& capture) {
    std::unique_ptr<HeldFrame> frame;
    wait_until([&]() {
        frame = std::move(capture.take_latest().frame);
        return frame != nullptr;
    }, "No frame arrived.");
    return frame;
}

} // namespace backend_test
