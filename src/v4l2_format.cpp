#include "v4l2_format.hpp"

#include "webcam_interface/yuv_convert.hpp"

#ifdef WEBCAM_WITH_JPEG
#include <turbojpeg.h>
#endif

#include <algorithm>

namespace webcam_interface::native {

CameraFormat camera_format(std::uint32_t pixel_format) noexcept {
    switch (pixel_format) {
    case V4L2_PIX_FMT_YUYV: return CameraFormat::yuy2;
    case V4L2_PIX_FMT_NV12: return CameraFormat::nv12;
    case V4L2_PIX_FMT_XBGR32: // Bytes B, G, R, X, as in Windows' RGB32
    case V4L2_PIX_FMT_ABGR32:
    case V4L2_PIX_FMT_BGR32: return CameraFormat::rgb32;
    case V4L2_PIX_FMT_MJPEG:
    case V4L2_PIX_FMT_JPEG: return CameraFormat::mjpeg;
    default: return CameraFormat::other;
    }
}

bool mjpeg_supported() noexcept {
#ifdef WEBCAM_WITH_JPEG
    return true;
#else
    return false;
#endif
}

TypeScan read_scan(std::uint32_t field) noexcept {
    return field == V4L2_FIELD_NONE ? TypeScan::progressive
        : field == V4L2_FIELD_ANY ? TypeScan::unknown
                                  : TypeScan::interlaced;
}

ColorMetadata read_color(const v4l2_pix_format& format, CameraFormat delivered) noexcept {
    ColorMetadata result;
    result.format = delivered == CameraFormat::nv12 ? YuvFormat::nv12 : YuvFormat::yuy2;
    std::uint32_t encoding = format.ycbcr_enc;
    if (encoding == V4L2_YCBCR_ENC_DEFAULT) {
        switch (format.colorspace) { // The defaults that the V4L2 documentation gives
        case V4L2_COLORSPACE_DEFAULT: break;
        case V4L2_COLORSPACE_REC709: encoding = V4L2_YCBCR_ENC_709; break;
        case V4L2_COLORSPACE_BT2020: encoding = V4L2_YCBCR_ENC_BT2020; break;
        case V4L2_COLORSPACE_SMPTE240M: encoding = V4L2_YCBCR_ENC_SMPTE240M; break;
        default: encoding = V4L2_YCBCR_ENC_601; break;
        }
    }
    switch (encoding) {
    case V4L2_YCBCR_ENC_DEFAULT: result.matrix = DeclaredMatrix::absent; break;
    case V4L2_YCBCR_ENC_601: result.matrix = DeclaredMatrix::bt601; break;
    case V4L2_YCBCR_ENC_709: result.matrix = DeclaredMatrix::bt709; break;
    default: result.matrix = DeclaredMatrix::unsupported; break;
    }
    switch (format.quantization) {
    case V4L2_QUANTIZATION_DEFAULT:
        // Only JPEG video is full range by default.
        result.range = format.colorspace == V4L2_COLORSPACE_DEFAULT ? DeclaredRange::absent
            : format.colorspace == V4L2_COLORSPACE_JPEG             ? DeclaredRange::full
                                                                    : DeclaredRange::limited;
        break;
    case V4L2_QUANTIZATION_FULL_RANGE: result.range = DeclaredRange::full; break;
    case V4L2_QUANTIZATION_LIM_RANGE: result.range = DeclaredRange::limited; break;
    default: result.range = DeclaredRange::unsupported; break;
    }
    return result;
}

V4l2FormatResult describe_format(
    const v4l2_pix_format& accepted, const CaptureMode& wanted, const CaptureOptions& options) {
    const auto format = camera_format(accepted.pixelformat);
    if (format != wanted.format || accepted.width != wanted.width || accepted.height != wanted.height) {
        return {std::nullopt, "the driver chose another format"};
    }
    if (wanted.width == 0 || wanted.height == 0 || wanted.width > static_cast<std::uint32_t>(kMaxDimension) ||
        wanted.height > static_cast<std::uint32_t>(kMaxDimension) ||
        std::uint64_t{wanted.width} * wanted.height * kBytesPerPixel > kMaxRgbaFrameBytes) {
        return {std::nullopt, "size is missing or outside the limits"};
    }
    if ((format == CameraFormat::yuy2 && wanted.width % 2U != 0U) ||
        (format == CameraFormat::nv12 && (wanted.width % 2U != 0U || wanted.height % 2U != 0U))) {
        return {std::nullopt, "size is odd"};
    }
    V4l2FrameFormat result;
    result.mode = wanted;
    result.delivered = format == CameraFormat::mjpeg ? CameraFormat::rgb32 : format;
    result.image_bytes = accepted.sizeimage;
    result.scan = read_scan(accepted.field);
    result.assume_progressive = options.assume_progressive;
    if (result.scan == TypeScan::interlaced) {
        return {std::nullopt, "video is interlaced"};
    }
    if (format == CameraFormat::mjpeg) {
        return mjpeg_supported() ? V4l2FormatResult{result, {}}
                                 : V4l2FormatResult{std::nullopt, "this build cannot decode MJPEG"};
    }
    const std::uint32_t row = wanted.width * (format == CameraFormat::rgb32 ? 4U : format == CameraFormat::yuy2 ? 2U : 1U);
    result.bytes_per_line = accepted.bytesperline == 0 ? row : accepted.bytesperline;
    if (result.bytes_per_line < row) {
        return {std::nullopt, "rows are too short"};
    }
    if (format != CameraFormat::rgb32) {
        const auto color = resolve_color_spec(read_color(accepted, format), options.color);
        if (!color) {
            return {std::nullopt, "colour metadata: " + std::string(to_string(color.error))};
        }
        result.color = color.value;
        result.chroma_mode = options.chroma_mode;
    }
    return {result, {}};
}

namespace {

[[nodiscard]] V4l2Converted decode_jpeg(
    const V4l2FrameFormat& format, const std::byte* data, std::size_t used) {
#ifdef WEBCAM_WITH_JPEG
    const std::unique_ptr<void, int (*)(tjhandle)> decoder{tjInitDecompress(), tjDestroy};
    if (!decoder) {
        return {std::nullopt, "The JPEG decoder could not start."};
    }
    const auto* const bytes = reinterpret_cast<const unsigned char*>(data);
    const auto size = static_cast<unsigned long>(used);
    int width{};
    int height{};
    int sampling{};
    int colours{};
    // USB cameras sometimes send a damaged picture. Only that one is dropped.
    if (tjDecompressHeader3(decoder.get(), bytes, size, &width, &height, &sampling, &colours) != 0 ||
        width != static_cast<int>(format.mode.width) || height != static_cast<int>(format.mode.height)) {
        return {std::nullopt, "A JPEG picture was damaged.", true};
    }
    RgbaFrame frame;
    frame.width = width;
    frame.height = height;
    frame.pixels.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * kBytesPerPixel);
    // TJPF_RGBA sets A to 255.
    if (tjDecompress2(decoder.get(), bytes, size, reinterpret_cast<unsigned char*>(frame.pixels.data()),
            width, 0, height, TJPF_RGBA, TJFLAG_STOPONWARNING) != 0) {
        return {std::nullopt, "A JPEG picture was damaged.", true};
    }
    return {std::move(frame), {}};
#else
    static_cast<void>(format);
    static_cast<void>(data);
    static_cast<void>(used);
    return {std::nullopt, "This build cannot decode MJPEG."};
#endif
}

} // namespace

V4l2Converted convert_frame(
    const V4l2FrameFormat& format, const std::byte* data, std::size_t used, std::size_t length) {
    used = std::min(used, length);
    if (used == 0) {
        return {std::nullopt, "A picture was empty.", true};
    }
    if (format.mode.format == CameraFormat::mjpeg) {
        return decode_jpeg(format, data, used);
    }
    const auto width = static_cast<std::int32_t>(format.mode.width);
    const auto height = static_cast<std::int32_t>(format.mode.height);
    const auto pitch = std::int64_t{format.bytes_per_line};
    if (format.delivered == CameraFormat::rgb32) {
        auto converted = convert_bgrx_to_rgba8(FrameLayout{data, used, 0, pitch, width, height});
        return converted
            ? V4l2Converted{std::move(converted.value), {}}
            : V4l2Converted{std::nullopt, "A picture was refused: " + std::string(to_string(converted.error)) + ".",
                  converted.error == CoreError::row_out_of_bounds};
    }
    YuvLayout layout;
    layout.format = format.delivered == CameraFormat::nv12 ? YuvFormat::nv12 : YuvFormat::yuy2;
    layout.width = width;
    layout.height = height;
    layout.luma_or_packed = PlaneView{data, used, 0, pitch};
    if (layout.format == YuvFormat::nv12) {
        // V4L2 defines that the chroma plane follows directly after all luma rows.
        layout.chroma = PlaneView{data, used,
            static_cast<std::size_t>(format.bytes_per_line) * static_cast<std::size_t>(height), pitch};
    }
    auto converted = convert_yuv_to_rgba8(layout, format.color, format.chroma_mode);
    return converted
        ? V4l2Converted{std::move(converted.value), {}}
        // A shortened picture is a lost USB packet, not a wrong format.
        : V4l2Converted{std::nullopt, "A picture was refused: " + std::string(to_string(converted.error)) + ".",
              converted.error == YuvError::row_out_of_bounds};
}

} // namespace webcam_interface::native
