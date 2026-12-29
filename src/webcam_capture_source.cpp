#include "webcam_capture_source.hpp"

#include "webcam_interface/preview_platform.hpp"

#include <chrono>
#include <stdexcept>
#include <utility>

namespace webcam_interface {
namespace {

using namespace webcam_interface::windows;

constexpr auto kOutOfMemory = static_cast<std::int32_t>(0x8007000EU);          // E_OUTOFMEMORY
constexpr auto kDeviceNotConnected = static_cast<std::int32_t>(0x8007048FU);   // Win32 1167
constexpr auto kPlatformUnavailable = static_cast<std::int32_t>(0xC00D36B0U);  // MF_E_PLATFORM_NOT_INITIALIZED
constexpr auto kDeviceInvalidated = static_cast<std::int32_t>(0xC00D3EA2U);    // MF_E_VIDEO_RECORDING_DEVICE_INVALIDATED

[[nodiscard]] SourceError classify(std::int32_t native_code) noexcept {
    switch (native_code) {
    case kOutOfMemory: return SourceError::out_of_memory;
    case kDeviceNotConnected:
    case kDeviceInvalidated: return SourceError::source_lost;
    case kPlatformUnavailable: return SourceError::restart_required;
    default: return SourceError::capture_failed;
    }
}

[[nodiscard]] SourceStatus failure(SourceError error, std::string message, std::int32_t code = 0) {
    return SourceStatus{error, code, std::move(message)};
}

[[nodiscard]] SourceStatus failure(const NativeStatus& status, const char* fallback) {
    return failure(classify(status.native_code),
        status.message.empty() ? std::string{fallback} : status.message, status.native_code);
}

[[nodiscard]] SourceState convert(CaptureState state) noexcept {
    switch (state) {
    case CaptureState::idle: return SourceState::idle;
    case CaptureState::starting: return SourceState::starting;
    case CaptureState::running: return SourceState::running;
    case CaptureState::stopping: return SourceState::stopping;
    case CaptureState::error: return SourceState::error;
    }
    return SourceState::error;
}

[[nodiscard]] SourceFreshness convert(FreshnessState state) noexcept {
    switch (state) {
    case FreshnessState::waiting: return SourceFreshness::waiting;
    case FreshnessState::no_frame_received: return SourceFreshness::no_frame;
    case FreshnessState::fresh: return SourceFreshness::fresh;
    case FreshnessState::stale: return SourceFreshness::stale;
    case FreshnessState::invalid_time: return SourceFreshness::invalid_time;
    }
    return SourceFreshness::invalid_time;
}

// The conversion gives gamma-coded RGB, but nothing proves which curve the camera used.
constexpr auto kTransfer = TransferFunction::srgb;
constexpr auto kTransferOrigin = ValueOrigin::assumed;

[[nodiscard]] SourceFormat convert(const CaptureFormat& format) {
    SourceFormat result;
    result.width = format.mode.width;
    result.height = format.mode.height;
    if (rate_group(format.mode) != RateGroup::unknown) {
        result.rate_numerator = format.mode.rate_numerator;
        result.rate_denominator = format.mode.rate_denominator;
    }
    result.transfer = kTransfer;
    result.transfer_origin = kTransferOrigin;
    result.camera = CameraDetails{format.mode.format, format.delivered, format.color,
        format.chroma_mode, format.assume_progressive};
    return result;
}

class ServiceSource final : public ICaptureSource {
public:
    ServiceSource(SourceKind kind, std::shared_ptr<BackendPlatform> platform)
        : kind_(kind), platform_(std::move(platform)), service_(platform_) {}

    [[nodiscard]] SourceKind kind() const noexcept override { return kind_; }

    [[nodiscard]] SourceStatus enumerate(std::uint64_t catalog_id) override {
        if (permanently_failed()) {
            return unavailable();
        }
        if (!finished()) {
            return failure(SourceError::busy, "This source is still listing or stopping.");
        }
        const auto request = service_.begin_enumeration();
        if (!request) {
            return failure(request.status, "Devices cannot be listed.");
        }
        catalog_id_ = catalog_id;
        return {};
    }

    [[nodiscard]] SourceCatalog catalog() const override {
        const auto native = service_.catalog();
        SourceCatalog result;
        result.catalog_id = catalog_id_;
        result.cleanup_confirmed = native.status.cleanup_confirmed;
        switch (native.state) {
        case CatalogState::idle: result.state = SourceCatalogState::none; break;
        case CatalogState::in_progress: result.state = SourceCatalogState::in_progress; break;
        case CatalogState::ready: result.state = SourceCatalogState::ready; break;
        case CatalogState::failed: result.state = SourceCatalogState::failed; break;
        }
        for (const auto& device : native.devices) {
            result.devices.push_back(SourceDevice{device.token.ordinal, device.display_name});
        }
        if (native.state == CatalogState::failed) {
            result.status = failure(native.status, "Device listing failed.");
            if (!result.cleanup_confirmed) {
                result.status.error = SourceError::restart_required;
            }
        }
        return result;
    }

    [[nodiscard]] SourceStatus start(
        std::uint64_t catalog_id,
        std::uint64_t source_device_id,
        const SourceOptions& options,
        std::int64_t session_id) override {
        const auto native = service_.catalog();
        if (catalog_id == 0 || catalog_id != catalog_id_ || native.state != CatalogState::ready ||
            source_device_id >= native.devices.size()) {
            return failure(SourceError::stale_selection, "List the devices again and choose one.");
        }
        if (!finished()) {
            return failure(SourceError::busy, "The previous capture is still stopping.");
        }
        if (permanently_failed()) {
            return unavailable();
        }
        CaptureOptions native_options;
        native_options.color = options.color;
        native_options.chroma_mode = options.chroma_mode;
        native_options.assume_progressive = options.assume_progressive;
        const auto started = service_.start(
            native.devices[static_cast<std::size_t>(source_device_id)].token, native_options);
        if (!started) {
            return failure(started.status, "The capture could not start.");
        }
        native_session_ = *started.value;
        session_id_ = session_id;
        return {};
    }

    void stop() noexcept override {
        if (native_session_ > 0) {
            // Repeating it for a session that already ended changes nothing.
            static_cast<void>(service_.stop(native_session_));
        }
    }

    [[nodiscard]] SourceSnapshot snapshot() const override {
        auto native = service_.snapshot();
        SourceSnapshot result;
        result.state = convert(native.state);
        result.session_id = session_id_;
        result.cleanup_confirmed = native.cleanup_confirmed;
        result.freshness = convert(native.freshness.state);
        if (native.freshness.state == FreshnessState::fresh ||
            native.freshness.state == FreshnessState::stale) {
            result.frame_age = native.freshness.age;
        }
        if (native.format) {
            result.format = convert(*native.format);
        }
        if (native.native_code != 0) {
            result.status = failure(classify(native.native_code),
                native.message.empty() ? std::string{"The capture failed."} : std::move(native.message),
                native.native_code);
        } else {
            // Not an error: names the step a slow stop is waiting for.
            result.status.message = std::move(native.message);
        }
        return result;
    }

    [[nodiscard]] std::optional<SourceFrame> take_latest() override {
        auto packet = service_.take_latest();
        if (!packet || packet->identity.session_id != native_session_) {
            return std::nullopt;
        }
        packet->identity.session_id = session_id_;
        return SourceFrame{std::move(*packet), kTransfer, kTransferOrigin};
    }

    [[nodiscard]] bool finished() const noexcept override {
        try {
            const auto native = service_.snapshot();
            return native.cleanup_confirmed &&
                (native.state == CaptureState::idle || native.state == CaptureState::error) &&
                service_.catalog().state != CatalogState::in_progress;
        } catch (...) {
            return false;
        }
    }

    [[nodiscard]] bool permanently_failed() const noexcept override {
        if (!platform_->availability().succeeded) {
            return true;
        }
        try {
            return !service_.catalog().status.cleanup_confirmed;
        } catch (...) {
            return false;
        }
    }

private:
    [[nodiscard]] SourceStatus unavailable() const {
        auto status = failure(platform_->availability(),
            "Cameras are unavailable until the application restarts.");
        status.error = SourceError::restart_required;
        return status;
    }

    // The ids are changed only by the capture's own serialised calls. finished() and
    // permanently_failed() do not read them, because other threads may call those.
    SourceKind kind_;
    std::shared_ptr<BackendPlatform> platform_;
    CaptureService service_;
    std::uint64_t catalog_id_{};
    std::int64_t native_session_{};
    std::int64_t session_id_{};
};

} // namespace

std::unique_ptr<ICaptureSource> make_service_source(
    SourceKind kind, std::shared_ptr<BackendPlatform> platform) {
    if (!platform) {
        throw std::invalid_argument("A capture source needs a platform.");
    }
    return std::make_unique<ServiceSource>(kind, std::move(platform));
}

std::unique_ptr<ICaptureSource> make_camera_source() {
    return make_service_source(SourceKind::camera, make_media_foundation_platform());
}

std::unique_ptr<ICaptureSource> make_test_pattern_source() {
    // PreviewPlatform lists only the pattern unless cameras are switched on, which never happens here.
    return make_service_source(SourceKind::test_pattern,
        std::make_shared<PreviewPlatform>(make_media_foundation_platform()));
}

} // namespace webcam_interface
