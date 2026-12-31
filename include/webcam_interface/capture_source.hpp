#pragma once

// Internal C++ interface between the capture runtime and each kind of source. Never installed,
// and never crosses the DLL boundary.

#include "webcam_interface/capture_mode.hpp"
#include "webcam_interface/color_format.hpp"
#include "webcam_interface/device_identity.hpp"
#include "webcam_interface/latest_frame_mailbox.hpp"

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace webcam_interface {

enum class SourceKind { test_pattern, camera, display };
enum class SourceState { idle, starting, running, stopping, error };
enum class SourceCatalogState { none, in_progress, ready, failed };
// "unchanged" is for a display that works but has nothing new to show.
enum class SourceFreshness { waiting, no_frame, fresh, stale, invalid_time, unchanged };
enum class TransferFunction { unknown, srgb };

enum class SourceError {
    none,
    invalid_argument,
    busy,
    stale_selection,
    unsupported,
    source_lost,
    capture_failed,
    restart_required,
    out_of_memory,
    internal
};

struct SourceStatus {
    SourceError error{SourceError::none};
    std::int32_t native_code{};
    std::string message; // Never empty for an error

    [[nodiscard]] explicit operator bool() const noexcept { return error == SourceError::none; }
};

struct SourceDevice {
    std::uint64_t source_device_id{}; // Valid only in this source's catalog that listed it
    std::string name;
    DeviceIdentity identity{};
    IdentityKind identity_kind{};
};

struct SourceCatalog {
    SourceCatalogState state{SourceCatalogState::none};
    std::uint64_t catalog_id{};
    std::vector<SourceDevice> devices;
    SourceStatus status;
    // False when a listing ended without proof that Windows was closed properly. The device kind
    // must then stay blocked for the rest of the process, even though no listing is running.
    bool cleanup_confirmed{true};
};

struct SourceOptions {
    ColorOverrides color;
    ChromaMode chroma_mode{ChromaMode::linear};
    bool assume_progressive{};
};

// Only cameras and the test pattern have one.
struct CameraDetails {
    CameraFormat camera_format{CameraFormat::other};
    CameraFormat delivered{CameraFormat::other};
    std::optional<ColorSpec> color; // YUV only
    ChromaMode chroma_mode{ChromaMode::replicate};
    bool assume_progressive{};
};

struct SourceFormat {
    std::uint32_t width{};
    std::uint32_t height{};
    std::uint32_t rate_numerator{}; // 0 when unknown or not fixed
    std::uint32_t rate_denominator{};
    TransferFunction transfer{TransferFunction::unknown};
    ValueOrigin transfer_origin{ValueOrigin::assumed};
    std::optional<CameraDetails> camera;
};

// A frame together with what is known about its own colours, so nobody has to combine it with a
// format that may already belong to a newer frame.
struct SourceFrame {
    FramePacket packet;
    TransferFunction transfer{TransferFunction::unknown};
    ValueOrigin transfer_origin{ValueOrigin::assumed};
};

struct SourceSnapshot {
    SourceState state{SourceState::idle};
    std::int64_t session_id{};
    bool cleanup_confirmed{true};
    SourceFreshness freshness{SourceFreshness::waiting};
    std::optional<std::chrono::nanoseconds> frame_age;
    std::optional<SourceFormat> format;
    SourceStatus status;
};

// One instance handles one SourceKind. The runtime joins their lists into the public catalog.
// The runtime chooses catalog and session ids, so they are unique in the whole process. Every
// frame carries the session id given to start().
class ICaptureSource {
public:
    // May wait for native work. The runtime destroys a source only after close() was true.
    virtual ~ICaptureSource() = default;

    [[nodiscard]] virtual SourceKind kind() const noexcept = 0;

    // None of these wait for native work.
    [[nodiscard]] virtual SourceStatus enumerate(std::uint64_t catalog_id) = 0;
    [[nodiscard]] virtual SourceCatalog catalog() const = 0;
    // Refuses unless catalog_id names the current catalog and that catalog is ready.
    [[nodiscard]] virtual SourceStatus start(
        std::uint64_t catalog_id,
        std::uint64_t source_device_id,
        const SourceOptions& options,
        std::int64_t session_id) = 0;
    // After this returns, take_latest() returns nothing from that session.
    virtual void stop() noexcept = 0;
    [[nodiscard]] virtual SourceSnapshot snapshot() const = 0;
    [[nodiscard]] virtual std::optional<SourceFrame> take_latest() = 0;

    // True when no camera work is left, so the device is free for others. False if that cannot be
    // determined. A listing that ended with cleanup_confirmed false is finished, but keeps the
    // device kind blocked.
    [[nodiscard]] virtual bool finished() const noexcept = 0;
    // True when this kind of device cannot be used again in this process.
    [[nodiscard]] virtual bool permanently_failed() const noexcept = 0;
    // For a source that is given up, once it has finished. Gives back what it keeps between
    // sessions, without waiting for it. True when destroying the source no longer waits for native
    // work; otherwise it is asked again. Nothing else may be started afterwards.
    [[nodiscard]] virtual bool close() noexcept = 0;
};

// Neither makes a camera call by itself.
[[nodiscard]] std::unique_ptr<ICaptureSource> make_camera_source();
[[nodiscard]] std::unique_ptr<ICaptureSource> make_test_pattern_source();

} // namespace webcam_interface
