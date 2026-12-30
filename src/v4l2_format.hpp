#pragma once

// Internal: turns V4L2 formats into portable, checked descriptions.

#include "webcam_interface/capture_service.hpp"

#include <linux/videodev2.h>

#include <cstdint>
#include <optional>
#include <string>

namespace webcam_interface::native {

[[nodiscard]] CameraFormat camera_format(std::uint32_t pixel_format) noexcept;

struct V4l2FrameFormat {
    CaptureMode mode;
    CameraFormat delivered{CameraFormat::other};
    std::uint32_t bytes_per_line{};
    std::uint32_t image_bytes{};
    ColorSpec color; // Not for RGB32
    ChromaMode chroma_mode{ChromaMode::replicate};
    TypeScan scan{TypeScan::unknown};
    bool assume_progressive{};
};

struct V4l2FormatResult {
    std::optional<V4l2FrameFormat> value;
    std::string reason;
};

[[nodiscard]] TypeScan read_scan(std::uint32_t field) noexcept;
[[nodiscard]] ColorMetadata read_color(const v4l2_pix_format& format, CameraFormat delivered) noexcept;

// Describes what the driver has accepted. "wanted" is the mode that was asked for.
[[nodiscard]] V4l2FormatResult describe_format(
    const v4l2_pix_format& accepted, const CaptureMode& wanted, const CaptureOptions& options);

struct V4l2Converted {
    std::optional<RgbaFrame> frame;
    std::string reason;
    bool damaged{}; // Only this picture is bad, so the next one may be fine
};

[[nodiscard]] V4l2Converted convert_frame(
    const V4l2FrameFormat& format, const std::byte* data, std::size_t used, std::size_t length);

// Whether MJPEG can be decoded in this build.
[[nodiscard]] bool mjpeg_supported() noexcept;

} // namespace webcam_interface::native
