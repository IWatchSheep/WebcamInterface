#include "webcam_interface/capture_api.h"

#include "process_runtime.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <exception>
#include <new>
#include <string_view>
#include <utility>

using namespace webcam_interface;

static_assert(WC_MAX_HELD_FRAMES == kMaxHeldFrames);
static_assert(WC_MAX_CAPTURES == kMaxCaptures);

namespace {

// The public handle types are never defined. They only name these two classes for the host.
[[nodiscard]] Capture* unwrap(wc_capture* handle) noexcept { return reinterpret_cast<Capture*>(handle); }
[[nodiscard]] wc_capture* wrap(Capture* capture) noexcept { return reinterpret_cast<wc_capture*>(capture); }
[[nodiscard]] const HeldFrame* unwrap(const wc_frame* handle) noexcept {
    return reinterpret_cast<const HeldFrame*>(handle);
}

// Copies as many whole UTF-8 characters as fit. Returns whether something was cut.
[[nodiscard]] std::uint32_t copy_text(std::string_view text, char (&output)[WC_TEXT_BYTES]) noexcept {
    text = text.substr(0, text.find('\0'));
    auto length = std::min<std::size_t>(text.size(), WC_TEXT_BYTES - 1U);
    const bool cut = length < text.size();
    // Do not end inside a character: its following bytes all look like 10xxxxxx.
    while (cut && length > 0 && (static_cast<unsigned char>(text[length]) & 0xC0U) == 0x80U) {
        --length;
    }
    std::memset(output, 0, sizeof(output));
    if (length > 0) { // An empty text may have no address, which memcpy does not allow.
        std::memcpy(output, text.data(), length);
    }
    return cut ? 1U : 0U;
}

void fill(wc_error& error, wc_result code, std::int32_t native_code, std::string_view message) noexcept {
    error.struct_size = sizeof(wc_error);
    error.code = code;
    error.native_code = native_code;
    error.message_truncated = copy_text(message, error.message);
}

[[nodiscard]] wc_result report(
    wc_error* error, wc_result code, std::string_view message = {}, std::int32_t native_code = 0) noexcept {
    if (error != nullptr) {
        fill(*error, code, native_code, message);
    }
    return code;
}

[[nodiscard]] wc_result invalid(wc_error* error, std::string_view message) noexcept {
    return report(error, WC_ERROR_INVALID_ARGUMENT, message);
}

[[nodiscard]] wc_result convert(SourceError error) noexcept {
    switch (error) {
    case SourceError::none: return WC_OK;
    case SourceError::invalid_argument: return WC_ERROR_INVALID_ARGUMENT;
    case SourceError::busy: return WC_ERROR_BUSY;
    case SourceError::stale_selection: return WC_ERROR_STALE_SELECTION;
    case SourceError::unsupported: return WC_ERROR_UNSUPPORTED;
    case SourceError::source_lost: return WC_ERROR_SOURCE_LOST;
    case SourceError::capture_failed: return WC_ERROR_CAPTURE_FAILED;
    case SourceError::restart_required: return WC_ERROR_RESTART_REQUIRED;
    case SourceError::out_of_memory: return WC_ERROR_OUT_OF_MEMORY;
    case SourceError::internal: return WC_ERROR_INTERNAL;
    }
    return WC_ERROR_INTERNAL;
}

[[nodiscard]] wc_result report(wc_error* error, const SourceStatus& status) noexcept {
    return report(error, convert(status.error), status.message, status.native_code);
}

void fill(wc_error& error, const SourceStatus& status) noexcept {
    fill(error, convert(status.error), status.native_code, status.message);
}

// Checks the error argument itself, then turns every exception into a result.
template <typename Work>
[[nodiscard]] wc_result guarded(wc_error* error, Work&& work) noexcept {
    if (error != nullptr && error->struct_size != sizeof(wc_error)) {
        return WC_ERROR_INVALID_ARGUMENT;
    }
    try {
        return work();
    } catch (const std::bad_alloc&) {
        return report(error, WC_ERROR_OUT_OF_MEMORY, "Not enough memory.");
    } catch (const std::exception& exception) {
        return report(error, WC_ERROR_INTERNAL, exception.what());
    } catch (...) {
        return report(error, WC_ERROR_INTERNAL, "Unexpected internal error.");
    }
}

template <typename Struct>
[[nodiscard]] bool usable(const Struct* value) noexcept {
    return value != nullptr && value->struct_size == sizeof(Struct);
}

// The size of wc_device in version 1.0, which had no identity.
constexpr std::uint32_t kDeviceSize10 = offsetof(wc_device, identity);

[[nodiscard]] bool usable(const wc_device* value) noexcept {
    return value != nullptr &&
        (value->struct_size == sizeof(wc_device) || value->struct_size == kDeviceSize10);
}

[[nodiscard]] wc_device_kind convert(SourceKind kind) noexcept {
    switch (kind) {
    case SourceKind::test_pattern: return WC_DEVICE_TEST_PATTERN;
    case SourceKind::camera: return WC_DEVICE_CAMERA;
    case SourceKind::display: return WC_DEVICE_DISPLAY;
    }
    return WC_DEVICE_NONE;
}

[[nodiscard]] wc_catalog_state convert(SourceCatalogState state) noexcept {
    switch (state) {
    case SourceCatalogState::none: return WC_CATALOG_NONE;
    case SourceCatalogState::in_progress: return WC_CATALOG_IN_PROGRESS;
    case SourceCatalogState::ready: return WC_CATALOG_READY;
    case SourceCatalogState::failed: return WC_CATALOG_FAILED;
    }
    return WC_CATALOG_FAILED;
}

[[nodiscard]] wc_capture_state convert(SourceState state) noexcept {
    switch (state) {
    case SourceState::idle: return WC_STATE_IDLE;
    case SourceState::starting: return WC_STATE_STARTING;
    case SourceState::running: return WC_STATE_RUNNING;
    case SourceState::stopping: return WC_STATE_STOPPING;
    case SourceState::error: return WC_STATE_ERROR;
    }
    return WC_STATE_ERROR;
}

[[nodiscard]] wc_freshness convert(SourceFreshness freshness) noexcept {
    switch (freshness) {
    case SourceFreshness::waiting: return WC_FRESHNESS_WAITING;
    case SourceFreshness::no_frame: return WC_FRESHNESS_NO_FRAME;
    case SourceFreshness::fresh: return WC_FRESHNESS_FRESH;
    case SourceFreshness::stale: return WC_FRESHNESS_STALE;
    case SourceFreshness::invalid_time: return WC_FRESHNESS_INVALID_TIME;
    case SourceFreshness::unchanged: return WC_FRESHNESS_UNCHANGED;
    }
    return WC_FRESHNESS_INVALID_TIME;
}

[[nodiscard]] std::uint32_t convert(ValueOrigin origin) noexcept {
    switch (origin) {
    case ValueOrigin::declared: return WC_ORIGIN_DECLARED;
    case ValueOrigin::assumed: return WC_ORIGIN_ASSUMED;
    case ValueOrigin::user_override: return WC_ORIGIN_CHOSEN;
    }
    return WC_ORIGIN_NONE;
}

[[nodiscard]] std::uint32_t convert(CameraFormat format) noexcept {
    switch (format) {
    case CameraFormat::rgb32: return WC_CAMERA_FORMAT_RGB32;
    case CameraFormat::yuy2: return WC_CAMERA_FORMAT_YUY2;
    case CameraFormat::nv12: return WC_CAMERA_FORMAT_NV12;
    case CameraFormat::mjpeg: return WC_CAMERA_FORMAT_MJPEG;
    case CameraFormat::other: return WC_CAMERA_FORMAT_OTHER;
    }
    return WC_CAMERA_FORMAT_OTHER;
}

[[nodiscard]] std::uint32_t convert(TransferFunction transfer) noexcept {
    return transfer == TransferFunction::srgb ? WC_TRANSFER_SRGB : WC_TRANSFER_UNKNOWN;
}

[[nodiscard]] std::uint32_t transfer_origin(TransferFunction transfer, ValueOrigin origin) noexcept {
    return transfer == TransferFunction::unknown ? WC_ORIGIN_NONE : convert(origin);
}

[[nodiscard]] wc_format convert(SourceKind kind, const SourceFormat& format) noexcept {
    wc_format result{};
    result.kind = convert(kind);
    result.width = format.width;
    result.height = format.height;
    result.rate_numerator = format.rate_numerator;
    result.rate_denominator = format.rate_denominator;
    result.pixel_format = WC_PIXEL_RGBA8;
    result.transfer = convert(format.transfer);
    result.transfer_origin = transfer_origin(format.transfer, format.transfer_origin);
    if (const auto& camera = format.camera) {
        result.camera_format = convert(camera->camera_format);
        result.delivered_format = convert(camera->delivered);
        result.progressive_assumed = camera->assume_progressive ? 1U : 0U;
        if (const auto& color = camera->color) {
            result.matrix = color->matrix.value == YuvMatrix::bt601 ? WC_MATRIX_BT601 : WC_MATRIX_BT709;
            result.matrix_origin = convert(color->matrix.origin);
            result.range = color->range.value == YuvRange::full ? WC_RANGE_FULL : WC_RANGE_LIMITED;
            result.range_origin = convert(color->range.origin);
            result.chroma =
                camera->chroma_mode == ChromaMode::linear ? WC_CHROMA_SMOOTH : WC_CHROMA_REPLICATE;
        }
    }
    return result;
}

[[nodiscard]] SourceStatus read_options(const wc_options* input, SourceOptions& output) {
    const auto refuse = [](SourceError error, const char* message) {
        return SourceStatus{error, 0, message};
    };
    if (input == nullptr) {
        return {};
    }
    if (input->struct_size != sizeof(wc_options)) {
        return refuse(SourceError::invalid_argument, "The options have an unknown size.");
    }
    if (input->reserved[0] != 0 || input->reserved[1] != 0 || input->reserved[2] != 0) {
        return refuse(SourceError::invalid_argument, "Reserved option fields must be 0.");
    }
    switch (input->matrix) {
    case WC_MATRIX_AUTO: break;
    case WC_MATRIX_BT601: output.color.matrix = MatrixOverride::bt601; break;
    case WC_MATRIX_BT709: output.color.matrix = MatrixOverride::bt709; break;
    default: return refuse(SourceError::invalid_argument, "The matrix option has an unknown value.");
    }
    switch (input->range) {
    case WC_RANGE_AUTO: break;
    case WC_RANGE_LIMITED: output.color.range = RangeOverride::limited; break;
    case WC_RANGE_FULL: output.color.range = RangeOverride::full; break;
    default: return refuse(SourceError::invalid_argument, "The range option has an unknown value.");
    }
    switch (input->chroma) {
    case WC_CHROMA_AUTO:
    case WC_CHROMA_SMOOTH: output.chroma_mode = ChromaMode::linear; break;
    case WC_CHROMA_REPLICATE: output.chroma_mode = ChromaMode::replicate; break;
    default: return refuse(SourceError::invalid_argument, "The chroma option has an unknown value.");
    }
    if (input->assume_progressive > 1U) {
        return refuse(SourceError::invalid_argument, "assume_progressive must be 0 or 1.");
    }
    output.assume_progressive = input->assume_progressive == 1U;
    if (input->width != 0 || input->height != 0 || input->rate_numerator != 0 ||
        input->rate_denominator != 0) {
        return refuse(SourceError::unsupported, "This version cannot choose a size or frame rate.");
    }
    return {};
}

constexpr std::string_view kNoCapture = "The capture is NULL.";

} // namespace

extern "C" {

uint32_t WC_CALL wc_abi_version(void) { return WC_ABI_VERSION; }

int64_t WC_CALL wc_clock_now_ns(void) {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        MonotonicClock::now().time_since_epoch()).count();
}

wc_result WC_CALL wc_create(const wc_create_info* info, wc_capture** out_capture, wc_error* error) {
    if (out_capture != nullptr) {
        *out_capture = nullptr;
    }
    return guarded(error, [&]() {
        if (out_capture == nullptr) {
            return invalid(error, "out_capture is NULL.");
        }
        if (!usable(info)) {
            return invalid(error, "The create info is NULL or has an unknown size.");
        }
        if (info->reserved[0] != 0 || info->reserved[1] != 0) {
            return invalid(error, "Reserved create info fields must be 0.");
        }
        if ((info->abi_version >> 16U) != WC_ABI_MAJOR || (info->abi_version & 0xFFFFU) > WC_ABI_MINOR) {
            return report(error, WC_ERROR_UNSUPPORTED, "The program needs another version of this library.");
        }
        Capture* created{};
        const auto status = process_runtime().create(created);
        *out_capture = wrap(created);
        return report(error, status);
    });
}

wc_result WC_CALL wc_enumerate(
    wc_capture* capture, wc_enumerate_flags flags, uint64_t* out_catalog_id, wc_error* error) {
    return guarded(error, [&]() {
        if (capture == nullptr) {
            return invalid(error, kNoCapture);
        }
        if ((flags & ~(WC_ENUMERATE_CAMERAS | WC_ENUMERATE_DISPLAYS)) != 0) {
            return invalid(error, "Unknown listing flag.");
        }
        if ((flags & WC_ENUMERATE_DISPLAYS) != 0) {
            return report(error, WC_ERROR_UNSUPPORTED, "This version cannot list displays.");
        }
        std::uint64_t catalog_id{};
        const auto status = unwrap(capture)->enumerate((flags & WC_ENUMERATE_CAMERAS) != 0, catalog_id);
        if (status && out_catalog_id != nullptr) {
            *out_catalog_id = catalog_id;
        }
        return report(error, status);
    });
}

wc_result WC_CALL wc_get_catalog(wc_capture* capture, wc_catalog* out_catalog, wc_error* error) {
    return guarded(error, [&]() {
        if (capture == nullptr) {
            return invalid(error, kNoCapture);
        }
        if (!usable(out_catalog)) {
            return invalid(error, "The catalog is NULL or has an unknown size.");
        }
        const auto catalog = unwrap(capture)->catalog();
        out_catalog->state = convert(catalog.state);
        out_catalog->catalog_id = catalog.catalog_id;
        out_catalog->device_count = static_cast<uint32_t>(catalog.devices.size());
        out_catalog->reserved = 0;
        fill(out_catalog->status, catalog.status);
        return report(error, WC_OK);
    });
}

wc_result WC_CALL wc_get_device(wc_capture* capture, uint64_t catalog_id, uint32_t index,
    wc_device* out_device, wc_error* error) {
    return guarded(error, [&]() {
        if (capture == nullptr) {
            return invalid(error, kNoCapture);
        }
        if (!usable(out_device)) {
            return invalid(error, "The device is NULL or has an unknown size.");
        }
        const auto catalog = unwrap(capture)->catalog();
        if (catalog_id == 0 || catalog.catalog_id != catalog_id) {
            return report(error, WC_ERROR_STALE_SELECTION, "This device list is out of date.");
        }
        if (catalog.state == SourceCatalogState::in_progress) {
            return report(error, WC_ERROR_BUSY, "The devices are still being listed.");
        }
        if (index >= catalog.devices.size()) {
            return invalid(error, "There is no device with this index.");
        }
        const auto& device = catalog.devices[index];
        out_device->kind = convert(device.kind);
        out_device->selection = wc_selection{catalog.catalog_id, device.device_id};
        out_device->name_truncated = copy_text(device.name, out_device->name);
        out_device->reserved = 0;
        if (out_device->struct_size > kDeviceSize10) {
            static_assert(std::tuple_size_v<DeviceIdentity> == WC_IDENTITY_BYTES);
            std::memcpy(out_device->identity, device.identity.data(), WC_IDENTITY_BYTES);
            out_device->identity_kind = static_cast<wc_identity_kind>(device.identity_kind);
            out_device->reserved_2 = 0;
        }
        return report(error, WC_OK);
    });
}

wc_result WC_CALL wc_start(wc_capture* capture, const wc_selection* selection,
    const wc_options* options, int64_t* out_session_id, wc_error* error) {
    return guarded(error, [&]() {
        if (capture == nullptr) {
            return invalid(error, kNoCapture);
        }
        if (selection == nullptr) {
            return invalid(error, "The selection is NULL.");
        }
        SourceOptions source_options;
        if (const auto status = read_options(options, source_options); !status) {
            return report(error, status);
        }
        std::int64_t session_id{};
        const auto status = unwrap(capture)->start(
            selection->catalog_id, selection->device_id, source_options, session_id);
        if (status && out_session_id != nullptr) {
            *out_session_id = session_id;
        }
        return report(error, status);
    });
}

wc_result WC_CALL wc_stop(wc_capture* capture, wc_error* error) {
    return guarded(error, [&]() {
        if (capture == nullptr) {
            return invalid(error, kNoCapture);
        }
        unwrap(capture)->stop();
        return report(error, WC_OK);
    });
}

wc_result WC_CALL wc_get_status(wc_capture* capture, wc_status* out_status, wc_error* error) {
    return guarded(error, [&]() {
        if (capture == nullptr) {
            return invalid(error, kNoCapture);
        }
        if (!usable(out_status)) {
            return invalid(error, "The status is NULL or has an unknown size.");
        }
        const auto snapshot = unwrap(capture)->snapshot();
        const auto& source = snapshot.source;
        out_status->state = convert(source.state);
        out_status->session_id = source.session_id;
        out_status->cleanup_confirmed = source.cleanup_confirmed ? 1U : 0U;
        out_status->freshness = convert(source.freshness);
        out_status->frame_age_ns = source.frame_age ? source.frame_age->count() : -1;
        out_status->frames_taken = snapshot.frames_taken;
        out_status->frames_skipped = snapshot.frames_skipped;
        out_status->kind = snapshot.kind ? convert(*snapshot.kind) : WC_DEVICE_NONE;
        out_status->has_format = snapshot.kind && source.format ? 1U : 0U;
        out_status->format =
            snapshot.kind && source.format ? convert(*snapshot.kind, *source.format) : wc_format{};
        fill(out_status->error, source.status);
        return report(error, WC_OK);
    });
}

wc_result WC_CALL wc_take_latest(wc_capture* capture, wc_frame** out_frame, wc_error* error) {
    if (out_frame != nullptr) {
        *out_frame = nullptr;
    }
    return guarded(error, [&]() {
        if (capture == nullptr) {
            return invalid(error, kNoCapture);
        }
        if (out_frame == nullptr) {
            return invalid(error, "out_frame is NULL.");
        }
        auto taken = unwrap(capture)->take_latest();
        if (taken.too_many_frames) {
            return report(error, WC_ERROR_TOO_MANY_FRAMES, "Release a held frame first.");
        }
        if (!taken.frame) {
            return report(error, WC_NO_NEW_FRAME);
        }
        *out_frame = reinterpret_cast<wc_frame*>(taken.frame.release());
        return report(error, WC_OK);
    });
}

wc_result WC_CALL wc_frame_view(const wc_frame* frame, wc_frame_info* out_info,
    const uint8_t** out_data, wc_error* error) {
    if (out_data != nullptr) {
        *out_data = nullptr;
    }
    return guarded(error, [&]() {
        if (frame == nullptr) {
            return invalid(error, "The frame is NULL.");
        }
        if (!usable(out_info)) {
            return invalid(error, "The frame info is NULL or has an unknown size.");
        }
        if (out_data == nullptr) {
            return invalid(error, "out_data is NULL.");
        }
        // Everything comes from this frame, never from the capture's current format.
        const auto& held = unwrap(frame)->frame;
        const auto& pixels = held.packet.frame;
        out_info->width = static_cast<uint32_t>(pixels.width);
        out_info->height = static_cast<uint32_t>(pixels.height);
        out_info->stride_bytes = static_cast<uint32_t>(pixels.width) * static_cast<uint32_t>(kBytesPerPixel);
        out_info->pixel_format = WC_PIXEL_RGBA8;
        out_info->transfer = convert(held.transfer);
        out_info->transfer_origin = transfer_origin(held.transfer, held.transfer_origin);
        out_info->reserved = 0;
        out_info->data_bytes = pixels.pixels.size();
        out_info->session_id = held.packet.identity.session_id;
        out_info->sequence = held.packet.identity.sequence;
        out_info->receive_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
            held.packet.received_at.time_since_epoch()).count();
        *out_data = reinterpret_cast<const uint8_t*>(pixels.pixels.data());
        return report(error, WC_OK);
    });
}

void WC_CALL wc_frame_release(wc_frame* frame) {
    delete reinterpret_cast<HeldFrame*>(frame);
}

wc_result WC_CALL wc_try_destroy(wc_capture** capture, wc_error* error) {
    return guarded(error, [&]() {
        if (capture == nullptr || *capture == nullptr) {
            return invalid(error, kNoCapture);
        }
        if (!process_runtime().try_destroy(unwrap(*capture))) {
            return report(error, WC_ERROR_BUSY, "The capture is still listing or closing.");
        }
        *capture = nullptr;
        return report(error, WC_OK);
    });
}

void WC_CALL wc_retire(wc_capture** capture) {
    if (capture != nullptr && *capture != nullptr) {
        // The runtime exists, because it made this capture.
        process_runtime().retire(unwrap(*capture));
        *capture = nullptr;
    }
}

uint32_t WC_CALL wc_retired_count(void) {
    try {
        return process_runtime().retired_count();
    } catch (...) {
        return 0; // The runtime could not be created, so no capture was ever given up.
    }
}

} // extern "C"
