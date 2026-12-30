// Cameras on Linux through Video4Linux2, with memory-mapped buffers.

#include "v4l2_api.hpp"
#include "v4l2_format.hpp"

#include <fcntl.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <condition_variable>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <system_error>
#include <thread>
#include <utility>

namespace webcam_interface::native {
namespace {

constexpr std::uint32_t kBuffers = 4;
constexpr std::uint32_t kListLimit = 256;

class SystemV4l2Api final : public V4l2Api {
public:
    std::vector<std::string> device_paths() override {
        namespace fs = std::filesystem;
        std::vector<std::pair<int, std::string>> found;
        std::error_code error;
        for (fs::directory_iterator entry("/dev", error), end; !error && entry != end; entry.increment(error)) {
            const auto name = entry->path().filename().string();
            if (name.size() > 5 && name.size() < 10 && name.compare(0, 5, "video") == 0 &&
                std::all_of(name.begin() + 5, name.end(), [](char c) { return c >= '0' && c <= '9'; })) {
                found.emplace_back(std::stoi(name.substr(5)), entry->path().string());
            }
        }
        std::sort(found.begin(), found.end());
        std::vector<std::string> result;
        for (auto& entry : found) {
            result.push_back(std::move(entry.second));
        }
        return result;
    }
    int open_device(const std::string& path) noexcept override {
        const int file = ::open(path.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
        return file < 0 ? -errno : file;
    }
    void close_device(int file) noexcept override { ::close(file); }
    DeviceFacts facts(int file) override {
        struct stat status{};
        if (::fstat(file, &status) < 0) {
            return {};
        }
        DeviceFacts result;
        // The file number is new for each device file the kernel creates. The device number is not.
        result.attachment = std::to_string(status.st_dev) + ':' + std::to_string(status.st_ino) + ':' +
            std::to_string(status.st_rdev);
        namespace fs = std::filesystem;
        const auto read = [](const fs::path& path) {
            std::string line;
            std::ifstream stream(path);
            std::getline(stream, line);
            return line;
        };
        const auto entry = fs::path("/sys/dev/char") /
            (std::to_string(major(status.st_rdev)) + ':' + std::to_string(minor(status.st_rdev)));
        result.index = read(entry / "index");
        std::error_code error;
        const auto part = fs::canonical(entry / "device", error);
        if (!error) {
            result.part = read(part / "bInterfaceNumber");
            if (!result.part.empty()) {
                const auto usb = part.parent_path();
                result.vendor = read(usb / "idVendor");
                result.product = read(usb / "idProduct");
                result.serial = read(usb / "serial");
            }
        }
        return result;
    }
    int control(int file, unsigned long request, void* argument) noexcept override {
        int result{};
        do {
            result = ::ioctl(file, request, argument);
        } while (result < 0 && errno == EINTR);
        return result < 0 ? -errno : result;
    }
    void* map(int file, std::size_t length, std::int64_t offset) noexcept override {
        void* const memory = ::mmap(nullptr, length, PROT_READ | PROT_WRITE, MAP_SHARED, file, static_cast<off_t>(offset));
        return memory == MAP_FAILED ? nullptr : memory;
    }
    int unmap(void* memory, std::size_t length) noexcept override {
        return ::munmap(memory, length) < 0 ? -errno : 0;
    }
    int create_wake() noexcept override {
        const int file = ::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
        return file < 0 ? -errno : file;
    }
    void wake(int wake_file) noexcept override {
        const std::uint64_t one = 1;
        // It can only fail when the counter is already set, which wakes just as well.
        if (::write(wake_file, &one, sizeof(one)) < 0) {
            return;
        }
    }
    WaitResult wait_for_frame(int file, int wake_file) noexcept override {
        pollfd files[2]{{file, POLLIN, 0}, {wake_file, POLLIN, 0}};
        int result{};
        do {
            result = ::poll(files, 2, -1);
        } while (result < 0 && errno == EINTR);
        if (result < 0) {
            return WaitResult::failed;
        }
        if (files[1].revents != 0) {
            std::uint64_t count{};
            if (::read(wake_file, &count, sizeof(count)) < 0) {
                return WaitResult::woken;
            }
            return WaitResult::woken;
        }
        return (files[0].revents & (POLLERR | POLLHUP | POLLNVAL)) != 0 ? WaitResult::failed : WaitResult::ready;
    }
};

[[nodiscard]] NativeStatus failure(int code, const char* step) {
    // "code" is -errno, which is also what the C interface reports.
    return NativeStatus::failure(code < 0 ? code : -EIO,
        std::string(step) + " failed: " + std::generic_category().message(code < 0 ? -code : EIO) + ".");
}

[[nodiscard]] bool can_stream(const v4l2_capability& capability) noexcept {
    const auto features = (capability.capabilities & V4L2_CAP_DEVICE_CAPS) != 0U
        ? capability.device_caps
        : capability.capabilities;
    return (features & V4L2_CAP_VIDEO_CAPTURE) != 0U && (features & V4L2_CAP_STREAMING) != 0U;
}

[[nodiscard]] std::wstring widen(const std::string& path) {
    std::wstring result;
    for (const char letter : path) {
        result.push_back(static_cast<wchar_t>(static_cast<unsigned char>(letter)));
    }
    return result;
}

[[nodiscard]] std::string narrow(const std::wstring& path) {
    std::string result;
    for (const wchar_t letter : path) {
        result.push_back(static_cast<char>(static_cast<unsigned char>(letter)));
    }
    return result;
}

template <std::size_t Size>
[[nodiscard]] std::string text_of(const __u8 (&field)[Size]) {
    const auto* const text = reinterpret_cast<const char*>(field);
    return {text, ::strnlen(text, Size)};
}

[[nodiscard]] DeviceIdentity hash_of(std::initializer_list<std::string_view> parts) {
    std::string text;
    for (const auto part : parts) {
        text.append(part).push_back('\0'); // Keeps "ab" + "c" apart from "a" + "bc"
    }
    return make_device_identity(std::as_bytes(std::span{text}));
}

void identify_by_place(NativeDevice& device, const v4l2_capability& capability, const DeviceFacts& facts) {
    const auto port = text_of(capability.bus_info);
    device.identity = port.empty() ? DeviceIdentity{}
        : hash_of({"v4l2 place", port, text_of(capability.driver), text_of(capability.card), facts.vendor,
              facts.product, facts.part, facts.index});
    device.identity_kind = port.empty() ? IdentityKind::unknown : IdentityKind::place;
}

void identify(NativeDevice& device, const v4l2_capability& capability, const DeviceFacts& facts) {
    if (facts.serial.empty() || facts.vendor.empty() || facts.product.empty()) {
        identify_by_place(device, capability, facts);
        return;
    }
    device.identity = hash_of({"v4l2 serial", facts.vendor, facts.product, facts.serial, facts.part, facts.index});
    device.identity_kind = IdentityKind::device;
}

// Follows the same asynchronous rules as the Windows reader: one read at a time, completed on
// another thread, and Flush cancels a read that has not completed.
class V4l2Session final : public NativeCaptureSession {
public:
    V4l2Session(std::shared_ptr<V4l2Api> api, std::string path, std::string attachment, const CaptureOptions& options)
        : api_(std::move(api)), path_(std::move(path)), attachment_(std::move(attachment)), options_(options) {}
    ~V4l2Session() override {
        join();
        close_all();
    }

    NativeStatus initialize(
        std::shared_ptr<CaptureCallbacks> callbacks,
        const std::function<bool()>& stop_requested) override {
        const auto stopped = []() { return NativeStatus::failure(-ECANCELED, "Capture startup stopped by request."); };
        if (stop_requested()) {
            return stopped();
        }
        file_ = api_->open_device(path_);
        if (file_ == -ENOENT || file_ == -ENODEV || file_ == -ENXIO) {
            return NativeStatus::failure(-ENODEV, "The camera is no longer connected.");
        }
        if (file_ < 0) {
            return failure(file_, "Opening the camera");
        }
        // The path may lead to another camera by now. The open file cannot change any more, so what is
        // true here stays true. Nothing has been asked of the camera yet.
        if (attachment_.empty() || api_->facts(file_).attachment != attachment_) {
            return NativeStatus::failure(-ESTALE,
                "The camera was plugged in again or replaced after it was listed. List the devices again.");
        }
        v4l2_capability capability{};
        if (const int code = api_->control(file_, VIDIOC_QUERYCAP, &capability); code < 0) {
            return failure(code, "Asking the camera what it can do");
        }
        if (!can_stream(capability)) {
            return NativeStatus::failure(-ENODEV, "This device is not a camera that can stream.");
        }
        if (stop_requested()) {
            return stopped();
        }
        if (auto status = negotiate(stop_requested); !status.succeeded) {
            return status;
        }
        if (auto status = prepare_buffers(); !status.succeeded) {
            return status;
        }
        if (stop_requested()) {
            return stopped();
        }
        wake_ = api_->create_wake();
        if (wake_ < 0) {
            return failure(wake_, "Preparing the camera thread");
        }
        int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        if (const int code = api_->control(file_, VIDIOC_STREAMON, &type); code < 0) {
            return failure(code, "Starting the camera");
        }
        streaming_ = true;
        callbacks_ = std::move(callbacks);
        worker_ = std::thread([this]() { run(); });
        created_ = true;
        return NativeStatus::success();
    }

    [[nodiscard]] std::uint32_t video_stream_index() const noexcept override { return 0; }
    [[nodiscard]] std::optional<MonotonicClock::duration> nominal_frame_period() const noexcept override {
        const auto& mode = format_.mode;
        if (mode.rate_numerator == 0 || mode.rate_denominator == 0) {
            return std::nullopt;
        }
        return std::chrono::nanoseconds{static_cast<std::int64_t>(
            std::uint64_t{1'000'000'000U} * mode.rate_denominator / mode.rate_numerator)};
    }
    [[nodiscard]] std::optional<CaptureFormat> format() const override {
        CaptureFormat result;
        result.mode = format_.mode;
        result.delivered = format_.delivered;
        if (format_.delivered != CameraFormat::rgb32) {
            result.color = format_.color;
        }
        result.chroma_mode = format_.chroma_mode;
        result.declared_scan = format_.scan;
        result.assume_progressive = format_.assume_progressive;
        return result;
    }

    std::int32_t read_sample() noexcept override {
        {
            std::lock_guard lock(gate_);
            read_pending_ = true;
        }
        changed_.notify_all();
        return 0;
    }
    std::int32_t flush() noexcept override {
        {
            // A frame that is already on its way must finish first.
            std::unique_lock lock(gate_);
            read_pending_ = false;
            flushing_ = true;
            api_->wake(wake_);
            changed_.wait(lock, [this]() { return !delivering_; });
        }
        callbacks_->begin_flush().complete_flush(kAllStreams);
        return 0;
    }
    NativeStatus revalidate_current_media_type() override { return NativeStatus::success(); }
    [[nodiscard]] bool reader_was_created() const noexcept override { return created_; }
    void release_reader_and_callback_references() noexcept override {
        join();
        callbacks_.reset();
    }
    // The file counts as the source, also when the start failed later.
    [[nodiscard]] bool source_was_created() const noexcept override { return file_ >= 0; }
    NativeStatus shutdown_source_once() noexcept override {
        close_all();
        return NativeStatus::success();
    }
    NativeStatus finish_media_foundation() noexcept override { return NativeStatus::success(); }
    [[nodiscard]] bool owner_must_remain_alive() const noexcept override { return false; }

private:
    struct Buffer {
        void* memory{};
        std::size_t length{};
    };
    struct Candidate {
        CaptureMode mode;
        std::uint32_t pixel_format{};
    };

    void add_rates(std::vector<Candidate>& candidates, std::uint32_t pixel_format, std::uint32_t width,
        std::uint32_t height) {
        const auto add = [&](std::uint32_t numerator, std::uint32_t denominator) {
            if (candidates.size() < 4096U) {
                candidates.push_back(Candidate{CaptureMode{width, height, numerator, denominator,
                    camera_format(pixel_format), static_cast<std::uint32_t>(candidates.size())}, pixel_format});
            }
        };
        bool any{};
        for (std::uint32_t index = 0; index < kListLimit; ++index) {
            v4l2_frmivalenum rate{};
            rate.index = index;
            rate.pixel_format = pixel_format;
            rate.width = width;
            rate.height = height;
            if (api_->control(file_, VIDIOC_ENUM_FRAMEINTERVALS, &rate) < 0) {
                break;
            }
            any = true;
            if (rate.type == V4L2_FRMIVAL_TYPE_DISCRETE) {
                add(rate.discrete.denominator, rate.discrete.numerator); // V4L2 counts seconds per picture
                continue;
            }
            // A range: use 30 pictures per second if it is inside, or else the fastest.
            const auto& least = rate.stepwise.min;
            const auto& most = rate.stepwise.max;
            const bool has30 = std::uint64_t{least.numerator} * 30U <= least.denominator &&
                std::uint64_t{most.numerator} * 30U >= most.denominator;
            has30 ? add(30, 1) : add(least.denominator, least.numerator);
            break;
        }
        if (!any) {
            add(0, 0); // Unknown
        }
    }

    [[nodiscard]] std::vector<Candidate> list_modes() {
        std::vector<Candidate> candidates;
        for (std::uint32_t index = 0; index < kListLimit; ++index) {
            v4l2_fmtdesc format{};
            format.index = index;
            format.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
            if (api_->control(file_, VIDIOC_ENUM_FMT, &format) < 0) {
                break;
            }
            const auto known = camera_format(format.pixelformat);
            if (known == CameraFormat::other || (known == CameraFormat::mjpeg && !mjpeg_supported())) {
                continue;
            }
            for (std::uint32_t place = 0; place < kListLimit; ++place) {
                v4l2_frmsizeenum size{};
                size.index = place;
                size.pixel_format = format.pixelformat;
                if (api_->control(file_, VIDIOC_ENUM_FRAMESIZES, &size) < 0) {
                    if (place == 0) { // The driver does not list sizes, so ask for the usual one.
                        add_rates(candidates, format.pixelformat, 640, 480);
                    }
                    break;
                }
                if (size.type == V4L2_FRMSIZE_TYPE_DISCRETE) {
                    add_rates(candidates, format.pixelformat, size.discrete.width, size.discrete.height);
                    continue;
                }
                const auto& range = size.stepwise;
                const auto nearest = [](std::uint32_t wanted, std::uint32_t least, std::uint32_t most, std::uint32_t step) {
                    const auto value = std::clamp(wanted, least, std::max(least, most));
                    return step == 0 ? value : least + (value - least) / step * step;
                };
                add_rates(candidates, format.pixelformat,
                    nearest(640, range.min_width, range.max_width, range.step_width),
                    nearest(480, range.min_height, range.max_height, range.step_height));
                break;
            }
        }
        return candidates;
    }

    [[nodiscard]] NativeStatus negotiate(const std::function<bool()>& stop_requested) {
        auto candidates = list_modes();
        std::sort(candidates.begin(), candidates.end(), [](const auto& left, const auto& right) {
            return capture_mode_before(left.mode, right.mode);
        });
        std::string reasons;
        std::size_t refused{};
        for (const auto& candidate : candidates) {
            if (stop_requested()) {
                return NativeStatus::failure(-ECANCELED, "Capture startup stopped during format negotiation.");
            }
            v4l2_format request{};
            request.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
            request.fmt.pix.width = candidate.mode.width;
            request.fmt.pix.height = candidate.mode.height;
            request.fmt.pix.pixelformat = candidate.pixel_format;
            request.fmt.pix.field = V4L2_FIELD_NONE;
            std::string reason;
            if (const int code = api_->control(file_, VIDIOC_S_FMT, &request); code == -EBUSY || code == -ENODEV) {
                return failure(code, "Choosing the video format"); // The same for every mode
            } else if (code < 0) {
                reason = "refused by the driver";
            } else {
                auto described = describe_format(request.fmt.pix, candidate.mode, options_);
                if (described.value) {
                    format_ = std::move(*described.value);
                    choose_rate();
                    return NativeStatus::success();
                }
                reason = std::move(described.reason);
            }
            if (refused++ < 4U) {
                reasons += (reasons.empty() ? "" : "; ") + std::to_string(candidate.mode.width) + "x" +
                    std::to_string(candidate.mode.height) + " " + std::string(to_string(candidate.mode.format)) +
                    ": " + reason;
            }
        }
        return NativeStatus::failure(-EINVAL,
            "No usable camera mode: " + (reasons.empty() ? "the camera lists none that this version can read" : reasons) + ".");
    }

    // The rate is only a wish. The driver answers with the one it uses.
    void choose_rate() {
        auto& mode = format_.mode;
        v4l2_streamparm rate{};
        rate.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        rate.parm.capture.timeperframe = {mode.rate_denominator, mode.rate_numerator};
        const int code = mode.rate_numerator == 0 ? api_->control(file_, VIDIOC_G_PARM, &rate)
                                                  : api_->control(file_, VIDIOC_S_PARM, &rate);
        const auto& used = rate.parm.capture.timeperframe;
        if (code >= 0 && used.numerator != 0 && used.denominator != 0) {
            mode.rate_numerator = used.denominator;
            mode.rate_denominator = used.numerator;
        }
    }

    [[nodiscard]] NativeStatus prepare_buffers() {
        v4l2_requestbuffers request{};
        request.count = kBuffers;
        request.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        request.memory = V4L2_MEMORY_MMAP;
        if (const int code = api_->control(file_, VIDIOC_REQBUFS, &request); code < 0) {
            return failure(code, "Reserving picture memory");
        }
        if (request.count < 2 || request.count > 32U) {
            return NativeStatus::failure(-ENOMEM, "The camera driver gave an unusable number of buffers.");
        }
        buffers_.reserve(request.count);
        for (std::uint32_t index = 0; index < request.count; ++index) {
            auto buffer = describe_buffer(index);
            if (const int code = api_->control(file_, VIDIOC_QUERYBUF, &buffer); code < 0) {
                return failure(code, "Reading picture memory");
            }
            if (buffer.length == 0 || buffer.length > kMaxAccessibleInputBytes) {
                return NativeStatus::failure(-EINVAL, "Frame input exceeds the 128 MiB limit.");
            }
            void* const memory = api_->map(file_, buffer.length, buffer.m.offset);
            if (memory == nullptr) {
                return NativeStatus::failure(-ENOMEM, "Picture memory could not be mapped.");
            }
            buffers_.push_back(Buffer{memory, buffer.length});
            buffer = describe_buffer(index);
            if (const int code = api_->control(file_, VIDIOC_QBUF, &buffer); code < 0) {
                return failure(code, "Queueing picture memory");
            }
        }
        return NativeStatus::success();
    }

    [[nodiscard]] static v4l2_buffer describe_buffer(std::uint32_t index) noexcept {
        v4l2_buffer buffer{};
        buffer.index = index;
        buffer.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buffer.memory = V4L2_MEMORY_MMAP;
        return buffer;
    }

    void join() noexcept {
        {
            std::lock_guard lock(gate_);
            stopping_ = true;
            if (wake_ >= 0) {
                api_->wake(wake_);
            }
        }
        changed_.notify_all();
        if (worker_.joinable()) {
            worker_.join();
        }
    }

    void close_all() noexcept {
        if (file_ >= 0 && streaming_) {
            int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
            // An unplugged camera refuses this. Closing the file ends the stream in any case.
            static_cast<void>(api_->control(file_, VIDIOC_STREAMOFF, &type));
            streaming_ = false;
        }
        for (const auto& buffer : buffers_) {
            api_->unmap(buffer.memory, buffer.length);
        }
        buffers_.clear();
        if (file_ >= 0) {
            api_->close_device(file_);
            file_ = -1;
        }
        if (wake_ >= 0) {
            api_->close_device(wake_);
            wake_ = -1;
        }
    }

    void run() noexcept {
        for (;;) {
            {
                std::unique_lock lock(gate_);
                changed_.wait(lock, [this]() { return stopping_ || (read_pending_ && !flushing_); });
                if (stopping_) {
                    return;
                }
            }
            v4l2_buffer buffer = describe_buffer(0);
            int code{};
            switch (api_->wait_for_frame(file_, wake_)) {
            case WaitResult::woken: continue; // Flushing or stopping
            case WaitResult::failed: code = lost_reason(); break;
            case WaitResult::ready: code = api_->control(file_, VIDIOC_DQBUF, &buffer); break;
            }
            if (code == -EAGAIN) {
                continue;
            }
            const auto now = MonotonicClock::now();
            {
                std::lock_guard lock(gate_);
                if (stopping_ || !read_pending_) {
                    continue; // The stream is about to end, so the buffer need not go back.
                }
                // Cleared first: the next read may be requested before this one has returned.
                read_pending_ = false;
                delivering_ = true;
            }
            const bool completed = code < 0 ? fail(code, now) : deliver(buffer, now);
            {
                std::lock_guard lock(gate_);
                delivering_ = false;
                if (!completed && !flushing_) {
                    read_pending_ = true;
                }
            }
            changed_.notify_all();
        }
    }

    // Why waiting failed. An unplugged camera answers every request with ENODEV.
    [[nodiscard]] int lost_reason() noexcept {
        v4l2_capability capability{};
        const int code = api_->control(file_, VIDIOC_QUERYCAP, &capability);
        return code < 0 ? code : -EIO;
    }

    [[nodiscard]] bool fail(int code, MonotonicClock::time_point now) noexcept {
        auto invocation = callbacks_->begin_read(0, 0, 0, false, now);
        ReadNotification notification;
        notification.received_at = now;
        notification.status = code;
        try {
            notification.message = code == -ENODEV ? "The camera was disconnected."
                                                   : failure(code, "Reading a picture").message;
        } catch (...) {
            notification.message.clear();
        }
        invocation.complete_read(std::move(notification));
        return true;
    }

    // Returns false when the picture was dropped and the read stays open.
    [[nodiscard]] bool deliver(const v4l2_buffer& filled, MonotonicClock::time_point now) noexcept {
        V4l2Converted converted;
        int code{-EIO};
        try {
            converted = convert(filled);
        } catch (const std::bad_alloc&) {
            code = -ENOMEM;
        } catch (...) {
        }
        // The pixels are copied, so the camera gets its memory back before anything else.
        auto buffer = describe_buffer(filled.index);
        const int queued = filled.index < buffers_.size() ? api_->control(file_, VIDIOC_QBUF, &buffer) : -EIO;
        if (queued < 0) {
            return fail(queued, now);
        }
        if (!converted.frame && converted.damaged) {
            return false;
        }
        auto invocation = callbacks_->begin_read(0, 0, 0, true, now);
        ReadNotification notification;
        notification.received_at = now;
        if (invocation.may_process_sample()) {
            notification.frame = std::move(converted.frame);
            if (!notification.frame) {
                notification.status = code;
                notification.message = std::move(converted.reason);
            }
        }
        invocation.complete_read(std::move(notification));
        return true;
    }

    [[nodiscard]] V4l2Converted convert(const v4l2_buffer& filled) {
        if (filled.index >= buffers_.size()) {
            return {std::nullopt, "The camera driver returned an unknown buffer."};
        }
        if ((filled.flags & V4L2_BUF_FLAG_ERROR) != 0U) {
            return {std::nullopt, "The camera driver marked a picture as damaged.", true};
        }
        // The driver says for each picture whether it is interlaced. "Any" says nothing.
        const auto scan = classify_scan(format_.scan, filled.field == V4L2_FIELD_ANY
            ? std::nullopt
            : std::optional{read_scan(filled.field) == TypeScan::interlaced});
        if (scan == ScanType::interlaced && !format_.assume_progressive) {
            return {std::nullopt, "The camera marks its video as interlaced, which is not supported. "
                "If the camera is really progressive, allow \"assume progressive\" to use it."};
        }
        if (scan == ScanType::ambiguous && !format_.assume_progressive) {
            return {std::nullopt, "The camera does not say whether its video is interlaced. "
                "Allow \"assume progressive\" to use it."};
        }
        const auto& buffer = buffers_[filled.index];
        return convert_frame(format_, static_cast<const std::byte*>(buffer.memory), filled.bytesused, buffer.length);
    }

    std::shared_ptr<V4l2Api> api_;
    std::string path_;
    std::string attachment_;
    CaptureOptions options_;
    V4l2FrameFormat format_;
    std::vector<Buffer> buffers_;
    std::shared_ptr<CaptureCallbacks> callbacks_;
    int file_{-1};
    int wake_{-1};
    bool streaming_{};
    bool created_{};
    std::mutex gate_;
    std::condition_variable changed_;
    bool read_pending_{};
    bool delivering_{};
    bool flushing_{};
    bool stopping_{};
    std::thread worker_;
};

class V4l2Platform final : public BackendPlatform {
public:
    explicit V4l2Platform(std::shared_ptr<V4l2Api> api) : api_(std::move(api)) {
        if (!api_) {
            throw std::invalid_argument("The V4L2 platform needs an API implementation.");
        }
    }

    // Asks each device for its name. This does not start the camera.
    BackendResult<std::vector<NativeDevice>> enumerate_video_devices() override {
        std::vector<NativeDevice> devices;
        std::vector<std::pair<v4l2_capability, DeviceFacts>> details;
        int refused{};
        for (const auto& path : api_->device_paths()) {
            const int file = api_->open_device(path);
            if (file < 0) {
                refused = file == -EACCES || file == -EPERM ? file : refused;
                continue;
            }
            v4l2_capability capability{};
            const int code = api_->control(file, VIDIOC_QUERYCAP, &capability);
            v4l2_fmtdesc format{};
            format.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
            // One webcam often has a second device file, which only gives metadata.
            const bool camera = code >= 0 && can_stream(capability) &&
                api_->control(file, VIDIOC_ENUM_FMT, &format) >= 0;
            DeviceFacts facts;
            try {
                facts = camera ? api_->facts(file) : DeviceFacts{};
            } catch (...) {
                api_->close_device(file);
                throw;
            }
            api_->close_device(file);
            if (!camera) {
                continue;
            }
            auto name = text_of(capability.card);
            NativeDevice device{name.empty() ? "Video capture device" : std::move(name), widen(path)};
            identify(device, capability, facts);
            device.attachment = facts.attachment;
            devices.push_back(std::move(device));
            details.emplace_back(capability, std::move(facts));
        }
        // Two cameras with one serial number: the number proves nothing, so the port has to.
        std::vector<bool> shared(devices.size());
        for (std::size_t i = 0; i < devices.size(); ++i) {
            for (std::size_t other = 0; other < devices.size(); ++other) {
                shared[i] = shared[i] || (other != i && devices[i].identity_kind == IdentityKind::device &&
                    devices[i].identity == devices[other].identity);
            }
        }
        for (std::size_t i = 0; i < devices.size(); ++i) {
            if (shared[i]) {
                identify_by_place(devices[i], details[i].first, details[i].second);
            }
        }
        if (devices.empty() && refused != 0) {
            return {std::nullopt, NativeStatus::failure(refused,
                "This user may not use the cameras. Add the user to the group \"video\" and log in again.")};
        }
        return {std::move(devices), NativeStatus::success()};
    }

    [[nodiscard]] std::unique_ptr<NativeCaptureSession> create_session(
        const NativeDevice& device, const CaptureOptions& options, NativeStatus& status) override {
        status = NativeStatus::success();
        return std::make_unique<V4l2Session>(api_, narrow(device.symbolic_link), device.attachment, options);
    }

private:
    std::shared_ptr<V4l2Api> api_;
};

} // namespace

std::shared_ptr<V4l2Api> make_system_v4l2_api() { return std::make_shared<SystemV4l2Api>(); }

std::shared_ptr<BackendPlatform> make_v4l2_platform(std::shared_ptr<V4l2Api> api) {
    return std::make_shared<V4l2Platform>(std::move(api));
}

std::shared_ptr<BackendPlatform> make_camera_platform() { return make_v4l2_platform(make_system_v4l2_api()); }

} // namespace webcam_interface::native
