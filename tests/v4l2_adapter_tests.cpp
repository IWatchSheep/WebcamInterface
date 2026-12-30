// Runs the real V4L2 backend over fake system calls. No test opens a device.

#include "backend_test_support.hpp"
#include "v4l2_api.hpp"
#include "v4l2_format.hpp"

#ifdef WEBCAM_WITH_JPEG
#include <turbojpeg.h>
#endif

#include <cerrno>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <set>

namespace {

using namespace backend_test;

struct Size {
    std::uint32_t width;
    std::uint32_t height;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> intervals; // Seconds per picture
};

struct Picture {
    std::vector<std::byte> data;
    std::uint32_t flags{};
    std::uint32_t field{V4L2_FIELD_NONE};
};

// One camera at "/dev/video0", and devices that only look like cameras.
class FakeV4l2 final : public V4l2Api {
public:
    std::vector<std::string> paths{"/dev/video0"};
    std::map<std::string, int> open_errors;
    std::set<std::string> metadata_devices;
    std::vector<std::pair<std::uint32_t, std::vector<Size>>> formats{
        {V4L2_PIX_FMT_YUYV, {{4, 2, {{1, 30}}}}}};
    std::map<unsigned long, int> errors; // Request to -errno
    std::uint32_t field{V4L2_FIELD_NONE};
    std::uint32_t colorspace{V4L2_COLORSPACE_DEFAULT};
    std::uint32_t encoding{V4L2_YCBCR_ENC_DEFAULT};
    std::uint32_t quantization{V4L2_QUANTIZATION_DEFAULT};
    std::uint32_t extra_row_bytes{};
    std::map<std::string, DeviceFacts> details; // By path
    std::map<std::string, std::string> ports;
    v4l2_pix_format chosen{};
    v4l2_fract chosen_interval{};

    // Test side
    void send(Picture picture) {
        std::lock_guard lock(gate_);
        pictures_.push_back(std::move(picture));
        changed_.notify_all();
    }
    void send_forever(Picture picture) {
        std::lock_guard lock(gate_);
        endless_ = std::move(picture);
        changed_.notify_all();
    }
    void unplug() {
        std::lock_guard lock(gate_);
        unplugged_ = true;
        changed_.notify_all();
    }
    void check_all_closed() {
        std::lock_guard lock(gate_);
        CHECK(files_.empty());
        CHECK(maps_.empty());
        CHECK(!streaming_);
        CHECK(!misused_);
    }
    [[nodiscard]] int queued() {
        std::lock_guard lock(gate_);
        return static_cast<int>(queue_.size());
    }
    [[nodiscard]] int stream_starts() {
        std::lock_guard lock(gate_);
        return stream_starts_;
    }

    std::vector<std::string> device_paths() override { return paths; }
    int open_device(const std::string& path) noexcept override {
        std::lock_guard lock(gate_);
        if (const auto error = open_errors.find(path); error != open_errors.end()) {
            return error->second;
        }
        files_[++next_file_] = path;
        return next_file_;
    }
    void close_device(int file) noexcept override {
        std::lock_guard lock(gate_);
        misused_ = misused_ || files_.erase(file) != 1;
        streaming_ = false;
        queue_.clear();
    }
    DeviceFacts facts(int file) override {
        std::lock_guard lock(gate_);
        const auto& path = files_.at(file);
        const auto known = details.find(path);
        DeviceFacts result = known == details.end() ? DeviceFacts{} : known->second;
        if (result.attachment.empty()) {
            result.attachment = "first " + path;
        }
        return result;
    }
    void* map(int, std::size_t length, std::int64_t offset) noexcept override {
        std::lock_guard lock(gate_);
        auto& memory = maps_[static_cast<std::uint32_t>(offset)];
        memory.assign(length, std::byte{});
        return memory.data();
    }
    int unmap(void* memory, std::size_t length) noexcept override {
        std::lock_guard lock(gate_);
        const auto erased = std::erase_if(maps_, [&](const auto& entry) {
            return entry.second.data() == memory && entry.second.size() == length;
        });
        misused_ = misused_ || erased != 1;
        return 0;
    }
    int create_wake() noexcept override {
        std::lock_guard lock(gate_);
        files_[++next_file_] = "wake";
        return next_file_;
    }
    void wake(int) noexcept override {
        std::lock_guard lock(gate_);
        woken_ = true;
        changed_.notify_all();
    }
    WaitResult wait_for_frame(int, int) noexcept override {
        std::unique_lock lock(gate_);
        changed_.wait(lock, [this]() { return woken_ || unplugged_ || !pictures_.empty() || endless_; });
        if (std::exchange(woken_, false)) {
            return WaitResult::woken;
        }
        return unplugged_ ? WaitResult::failed : WaitResult::ready;
    }

    int control(int file, unsigned long request, void* argument) noexcept override {
        std::lock_guard lock(gate_);
        const auto path = files_.find(file);
        if (path == files_.end()) {
            misused_ = true;
            return -EBADF;
        }
        if (unplugged_) {
            return -ENODEV;
        }
        if (const auto error = errors.find(request); error != errors.end()) {
            return error->second;
        }
        const bool metadata = metadata_devices.count(path->second) != 0;
        switch (request) {
        case VIDIOC_QUERYCAP: {
            auto& value = *static_cast<v4l2_capability*>(argument);
            std::strcpy(reinterpret_cast<char*>(value.card), "Fake camera");
            const auto port = ports.find(path->second);
            std::strcpy(reinterpret_cast<char*>(value.bus_info), port == ports.end() ? "usb-1" : port->second.c_str());
            value.capabilities = V4L2_CAP_DEVICE_CAPS | V4L2_CAP_VIDEO_CAPTURE | V4L2_CAP_STREAMING;
            value.device_caps = V4L2_CAP_STREAMING | (metadata ? V4L2_CAP_META_CAPTURE : V4L2_CAP_VIDEO_CAPTURE);
            return 0;
        }
        case VIDIOC_ENUM_FMT: {
            auto& value = *static_cast<v4l2_fmtdesc*>(argument);
            if (value.index >= formats.size()) {
                return -EINVAL;
            }
            value.pixelformat = formats[value.index].first;
            return 0;
        }
        case VIDIOC_ENUM_FRAMESIZES: {
            auto& value = *static_cast<v4l2_frmsizeenum*>(argument);
            const auto* const sizes = sizes_of(value.pixel_format);
            if (sizes == nullptr || value.index >= sizes->size()) {
                return -EINVAL;
            }
            value.type = V4L2_FRMSIZE_TYPE_DISCRETE;
            value.discrete = {(*sizes)[value.index].width, (*sizes)[value.index].height};
            return 0;
        }
        case VIDIOC_ENUM_FRAMEINTERVALS: {
            auto& value = *static_cast<v4l2_frmivalenum*>(argument);
            for (const auto& size : *sizes_of(value.pixel_format)) {
                if (size.width == value.width && size.height == value.height && value.index < size.intervals.size()) {
                    value.type = V4L2_FRMIVAL_TYPE_DISCRETE;
                    value.discrete = {size.intervals[value.index].first, size.intervals[value.index].second};
                    return 0;
                }
            }
            return -EINVAL;
        }
        case VIDIOC_S_FMT: {
            auto& value = static_cast<v4l2_format*>(argument)->fmt.pix;
            const auto bytes = value.pixelformat == V4L2_PIX_FMT_YUYV ? 2U : value.pixelformat == V4L2_PIX_FMT_XBGR32 ? 4U : 1U;
            value.bytesperline = value.pixelformat == V4L2_PIX_FMT_MJPEG ? 0 : value.width * bytes + extra_row_bytes;
            value.sizeimage = value.pixelformat == V4L2_PIX_FMT_MJPEG ? 65536
                : value.bytesperline * value.height * (value.pixelformat == V4L2_PIX_FMT_NV12 ? 3U : 2U) / 2U;
            value.field = field;
            value.colorspace = colorspace;
            value.ycbcr_enc = encoding;
            value.quantization = quantization;
            chosen = value;
            return 0;
        }
        case VIDIOC_S_PARM:
            chosen_interval = static_cast<v4l2_streamparm*>(argument)->parm.capture.timeperframe;
            return 0;
        case VIDIOC_G_PARM: return 0;
        case VIDIOC_REQBUFS: return 0;
        case VIDIOC_QUERYBUF: {
            auto& value = *static_cast<v4l2_buffer*>(argument);
            value.length = std::max<std::uint32_t>(chosen.sizeimage, 1);
            value.m.offset = value.index * 0x100000U;
            return 0;
        }
        case VIDIOC_QBUF: {
            const auto index = static_cast<v4l2_buffer*>(argument)->index;
            misused_ = misused_ || std::count(queue_.begin(), queue_.end(), index) != 0;
            queue_.push_back(index);
            return 0;
        }
        case VIDIOC_DQBUF: {
            if (queue_.empty() || (pictures_.empty() && !endless_)) {
                return -EAGAIN;
            }
            Picture picture;
            if (pictures_.empty()) {
                picture = *endless_;
            } else {
                picture = std::move(pictures_.front());
                pictures_.pop_front();
            }
            auto& value = *static_cast<v4l2_buffer*>(argument);
            value.index = queue_.front();
            queue_.pop_front();
            auto& memory = maps_[value.index * 0x100000U];
            std::copy_n(picture.data.begin(), std::min(picture.data.size(), memory.size()), memory.begin());
            value.bytesused = static_cast<std::uint32_t>(picture.data.size());
            value.flags = picture.flags;
            value.field = picture.field;
            return 0;
        }
        case VIDIOC_STREAMON: streaming_ = true; ++stream_starts_; return 0;
        case VIDIOC_STREAMOFF: streaming_ = false; return 0;
        default: misused_ = true; return -ENOTTY;
        }
    }

private:
    [[nodiscard]] const std::vector<Size>* sizes_of(std::uint32_t pixel_format) const {
        for (const auto& [format, sizes] : formats) {
            if (format == pixel_format) {
                return &sizes;
            }
        }
        return nullptr;
    }

    std::mutex gate_;
    std::condition_variable changed_;
    std::map<int, std::string> files_;
    std::map<std::uint32_t, std::vector<std::byte>> maps_;
    std::deque<std::uint32_t> queue_;
    std::deque<Picture> pictures_;
    std::optional<Picture> endless_;
    bool woken_{};
    bool unplugged_{};
    bool streaming_{};
    bool misused_{};
    int next_file_{2};
    int stream_starts_{};
};

std::vector<std::byte> bytes(std::size_t count, std::initializer_list<int> repeated) {
    std::vector<std::byte> result;
    while (result.size() < count) {
        for (const int value : repeated) {
            result.push_back(static_cast<std::byte>(value));
        }
    }
    result.resize(count);
    return result;
}

const Picture kGrey{bytes(16, {126, 128}), 0, V4L2_FIELD_NONE}; // 4x2 YUY2

std::int64_t start_with(TestService& service, const CaptureOptions& options = {}) {
    const auto catalog = enumerate_devices(service);
    CHECK_EQ(catalog.devices.size(), 1U);
    const auto started = service.start(catalog.devices.front().token, options);
    CHECK(started);
    return *started.value;
}

FramePacket next_frame(TestService& service) {
    std::optional<FramePacket> packet;
    wait_until([&]() { packet = service.take_latest(); return packet.has_value(); }, "No frame arrived.");
    return std::move(*packet);
}

void stop_all(TestService& service, FakeV4l2& api, std::int64_t session) {
    CHECK(service.stop(session).succeeded);
    wait_for_state(service, CaptureState::idle, "It did not stop.");
    api.check_all_closed();
}

CaptureSnapshot wait_for_failure(TestService& service, FakeV4l2& api) {
    wait_for_state(service, CaptureState::error, "It did not fail.");
    api.check_all_closed();
    return service.snapshot();
}

void test_listing() {
    const auto api = std::make_shared<FakeV4l2>();
    TestService service(make_v4l2_platform(api));
    // The metadata file of the same webcam and a device in use elsewhere are left out.
    api->paths = {"/dev/video0", "/dev/video1", "/dev/video2"};
    api->metadata_devices = {"/dev/video1"};
    api->open_errors["/dev/video2"] = -EBUSY;
    auto catalog = enumerate_devices(service);
    CHECK(catalog.state == CatalogState::ready && catalog.devices.size() == 1);
    CHECK_EQ(catalog.devices[0].display_name, "Fake camera");
    CHECK(catalog.devices[0].identity != DeviceIdentity{});
    CHECK_EQ(api->stream_starts(), 0);
    api->check_all_closed();
    // No permission is a reason, not an empty list.
    api->open_errors["/dev/video0"] = -EACCES;
    catalog = enumerate_devices(service);
    CHECK(catalog.state == CatalogState::failed);
    CHECK_EQ(catalog.status.native_code, -EACCES);
    CHECK(catalog.status.message.find("group \"video\"") != std::string::npos);
    api->paths.clear();
    catalog = enumerate_devices(service);
    CHECK(catalog.state == CatalogState::ready && catalog.devices.empty());
}

void test_identity() {
    const auto api = std::make_shared<FakeV4l2>();
    TestService service(make_v4l2_platform(api));
    const std::string one = "/dev/video0";
    const std::string two = "/dev/video1";
    const auto list = [&](std::vector<std::string> paths) {
        api->paths = std::move(paths);
        auto catalog = enumerate_devices(service);
        CHECK(catalog.state == CatalogState::ready && catalog.devices.size() == api->paths.size());
        return catalog.devices;
    };
    // Without a serial number, the port and the model decide, not the name of the device file.
    api->ports = {{one, "usb-1.1"}, {two, "usb-1.2"}};
    const auto first = list({one, two});
    CHECK(first[0].identity_kind == IdentityKind::place && first[1].identity_kind == IdentityKind::place);
    CHECK(first[0].identity != first[1].identity);
    // The same camera got another number, and another camera got its old one.
    api->ports = {{one, "usb-1.2"}, {two, "usb-1.1"}};
    const auto swapped = list({one, two});
    CHECK(swapped[0].identity == first[1].identity && swapped[1].identity == first[0].identity);
    // Another model in the same port.
    api->details[one].product = "other";
    CHECK(list({one})[0].identity != swapped[0].identity);

    // A serial number is recognised in every port.
    api->details[one] = {"", "1234", "5678", "Serial-A", "00", "0"};
    const auto serial = list({one})[0];
    CHECK(serial.identity_kind == IdentityKind::device);
    api->ports[one] = "usb-7";
    CHECK(list({one})[0].identity == serial.identity);
    // Upper and lower case are different numbers here.
    api->details[one].serial = "serial-a";
    CHECK(list({one})[0].identity != serial.identity);
    // Two cameras with the same number: it proves nothing, so the ports decide.
    api->details[two] = api->details[one];
    const auto twins = list({one, two});
    CHECK(twins[0].identity_kind == IdentityKind::place && twins[1].identity_kind == IdentityKind::place);
    CHECK(twins[0].identity != twins[1].identity);
    // Nothing to go by means unknown.
    api->details.clear();
    api->ports[one] = "";
    const auto unknown = list({one})[0];
    CHECK(unknown.identity_kind == IdentityKind::unknown && unknown.identity == DeviceIdentity{});
    api->check_all_closed();
}

// Between the list and the start, another camera took over the path.
void test_replaced() {
    const auto api = std::make_shared<FakeV4l2>();
    TestService service(make_v4l2_platform(api));
    const auto listed = enumerate_devices(service).devices.front();
    api->details["/dev/video0"].attachment = "second";
    CHECK(service.start(listed.token, {}));
    auto failed = wait_for_failure(service, *api);
    CHECK_EQ(failed.native_code, -ESTALE);
    CHECK(failed.message.find("List the devices again.") != std::string::npos);
    CHECK_EQ(api->stream_starts(), 0);
    CHECK_EQ(api->chosen.width, 0U); // It was not even set up
    // Unplugged and nothing in its place.
    api->open_errors["/dev/video0"] = -ENOENT;
    CHECK(service.start(listed.token, {}));
    CHECK_EQ(wait_for_failure(service, *api).native_code, -ENODEV);
    // A new list works.
    api->open_errors.clear();
    const auto session = start_with(service);
    api->send(kGrey);
    static_cast<void>(next_frame(service));
    stop_all(service, *api, session);
}

void test_mode_choice() {
    const auto api = std::make_shared<FakeV4l2>();
    TestService service(make_v4l2_platform(api));
    api->formats = {{V4L2_PIX_FMT_NV12, {{1280, 720, {{1, 30}}}, {640, 480, {{1, 15}}}}},
        {V4L2_PIX_FMT_H264, {{640, 480, {{1, 30}}}}},
        {V4L2_PIX_FMT_YUYV, {{320, 240, {{1, 30}}}, {640, 480, {{1, 60}, {1, 30}, {1, 10}}}}}};
    const auto session = start_with(service);
    wait_until([&]() { return service.snapshot().format.has_value(); }, "It did not start.");
    const auto format = *service.snapshot().format;
    CHECK(format.mode.format == CameraFormat::yuy2 && format.mode.width == 640 && format.mode.height == 480);
    CHECK(format.mode.rate_numerator == 30 && format.mode.rate_denominator == 1);
    CHECK(api->chosen_interval.numerator == 1 && api->chosen_interval.denominator == 30);
    stop_all(service, *api, session);
    // Nothing usable gives a reason.
    api->formats = {{V4L2_PIX_FMT_H264, {{640, 480, {{1, 30}}}}}};
    static_cast<void>(start_with(service));
    CHECK(wait_for_failure(service, *api).message.find("No usable camera mode") != std::string::npos);
}

void test_frames() {
    const auto near = [](std::byte value, int wanted) { return std::abs(std::to_integer<int>(value) - wanted) <= 2; };
    for (const std::uint32_t padding : {0U, 12U}) {
        // Each format shows a red picture, with wrong values in the padding.
        for (const auto pixel_format : {V4L2_PIX_FMT_YUYV, V4L2_PIX_FMT_NV12, V4L2_PIX_FMT_XBGR32}) {
            const auto api = std::make_shared<FakeV4l2>();
            TestService service(make_v4l2_platform(api));
            api->formats = {{pixel_format, {{4, 2, {{1, 30}}}}}};
            api->extra_row_bytes = padding;
            Picture picture;
            const auto row = [&](std::initializer_list<int> pattern, std::size_t used) {
                auto data = bytes(used, pattern);
                data.resize(used + padding, std::byte{0x55});
                picture.data.insert(picture.data.end(), data.begin(), data.end());
            };
            for (int y = 0; y < 2; ++y) {
                if (pixel_format == V4L2_PIX_FMT_YUYV) {
                    row({81, 90, 81, 240}, 8);
                } else if (pixel_format == V4L2_PIX_FMT_NV12) {
                    row({81}, 4);
                } else {
                    row({0, 0, 255, 7}, 16);
                }
            }
            if (pixel_format == V4L2_PIX_FMT_NV12) {
                row({90, 240}, 4);
            }
            const auto session = start_with(service);
            api->send(picture);
            const auto frame = next_frame(service).frame;
            CHECK(frame.width == 4 && frame.height == 2 && frame.pixels.size() == 32);
            for (std::size_t i = 0; i < frame.pixels.size(); i += 4) {
                CHECK(near(frame.pixels[i], 255) && near(frame.pixels[i + 1], 0) && near(frame.pixels[i + 2], 0));
                CHECK_EQ(frame.pixels[i + 3], std::byte{255});
            }
            stop_all(service, *api, session);
        }
    }
}

void test_colour() {
    const auto read = [](std::uint32_t space, std::uint32_t encoding, std::uint32_t quantization) {
        v4l2_pix_format format{};
        format.colorspace = space;
        format.ycbcr_enc = encoding;
        format.quantization = quantization;
        return read_color(format, CameraFormat::yuy2);
    };
    auto color = read(V4L2_COLORSPACE_DEFAULT, 0, 0);
    CHECK(color.matrix == DeclaredMatrix::absent && color.range == DeclaredRange::absent);
    color = read(V4L2_COLORSPACE_SRGB, 0, 0);
    CHECK(color.matrix == DeclaredMatrix::bt601 && color.range == DeclaredRange::limited);
    color = read(V4L2_COLORSPACE_REC709, 0, 0);
    CHECK(color.matrix == DeclaredMatrix::bt709 && color.range == DeclaredRange::limited);
    color = read(V4L2_COLORSPACE_JPEG, 0, 0);
    CHECK(color.matrix == DeclaredMatrix::bt601 && color.range == DeclaredRange::full);
    color = read(V4L2_COLORSPACE_SRGB, V4L2_YCBCR_ENC_709, V4L2_QUANTIZATION_FULL_RANGE);
    CHECK(color.matrix == DeclaredMatrix::bt709 && color.range == DeclaredRange::full);
    CHECK(read(V4L2_COLORSPACE_BT2020, 0, 0).matrix == DeclaredMatrix::unsupported);
    CHECK(read(0, 0, 77).range == DeclaredRange::unsupported);

    // A colour space that cannot be converted is refused with a reason.
    const auto api = std::make_shared<FakeV4l2>();
    TestService service(make_v4l2_platform(api));
    api->colorspace = V4L2_COLORSPACE_BT2020;
    static_cast<void>(start_with(service));
    CHECK(wait_for_failure(service, *api).message.find("colour metadata") != std::string::npos);
}

void test_interlaced() {
    const struct {
        std::uint32_t format_field;
        std::uint32_t picture_field;
        bool assume;
        bool works;
    } cases[] = {{V4L2_FIELD_NONE, V4L2_FIELD_NONE, false, true}, {V4L2_FIELD_NONE, V4L2_FIELD_ANY, false, true},
        {V4L2_FIELD_ANY, V4L2_FIELD_NONE, false, true}, {V4L2_FIELD_ANY, V4L2_FIELD_ANY, false, false},
        {V4L2_FIELD_ANY, V4L2_FIELD_ANY, true, true}, {V4L2_FIELD_NONE, V4L2_FIELD_INTERLACED, false, false},
        {V4L2_FIELD_NONE, V4L2_FIELD_INTERLACED, true, true}, {V4L2_FIELD_INTERLACED, V4L2_FIELD_NONE, true, false}};
    for (const auto& entry : cases) {
        const auto api = std::make_shared<FakeV4l2>();
        TestService service(make_v4l2_platform(api));
        api->field = entry.format_field;
        CaptureOptions options;
        options.assume_progressive = entry.assume;
        const auto session = start_with(service, options);
        auto picture = kGrey;
        picture.field = entry.picture_field;
        api->send(picture);
        if (entry.works) {
            static_cast<void>(next_frame(service));
            stop_all(service, *api, session);
        } else {
            CHECK(wait_for_failure(service, *api).message.find("interlaced") != std::string::npos);
        }
    }
}

// A damaged or shortened picture is dropped. The capture goes on and the buffer goes back.
void test_damaged_frames() {
    const auto api = std::make_shared<FakeV4l2>();
    TestService service(make_v4l2_platform(api));
    const auto session = start_with(service);
    for (int i = 0; i < 10; ++i) {
        auto damaged = kGrey;
        damaged.flags = V4L2_BUF_FLAG_ERROR;
        api->send(damaged);
        damaged = kGrey;
        damaged.data.resize(i);
        api->send(damaged);
    }
    api->send(kGrey);
    const auto packet = next_frame(service);
    CHECK_EQ(packet.identity.sequence, 1);
    wait_until([&]() { return api->queued() == 4; }, "A buffer was not given back.");
    stop_all(service, *api, session);
}

void test_unplugged() {
    const auto api = std::make_shared<FakeV4l2>();
    TestService service(make_v4l2_platform(api));
    static_cast<void>(start_with(service));
    api->send(kGrey);
    static_cast<void>(next_frame(service));
    api->unplug();
    const auto failed = wait_for_failure(service, *api);
    CHECK_EQ(failed.native_code, -ENODEV);
    CHECK(failed.message.find("disconnected") != std::string::npos);
}

// Whatever fails during the start, everything opened so far is closed again.
void test_start_failures() {
    for (const auto request : {VIDIOC_S_FMT, VIDIOC_REQBUFS, VIDIOC_QUERYBUF, VIDIOC_QBUF, VIDIOC_STREAMON}) {
        const auto api = std::make_shared<FakeV4l2>();
        TestService service(make_v4l2_platform(api));
        api->errors[request] = -EBUSY;
        static_cast<void>(start_with(service));
        const auto failed = wait_for_failure(service, *api);
        CHECK_EQ(failed.native_code, -EBUSY);
        CHECK(!failed.message.empty());
        // The next start works.
        api->errors.clear();
        const auto session = start_with(service);
        api->send(kGrey);
        static_cast<void>(next_frame(service));
        stop_all(service, *api, session);
    }
}

void test_stop_while_waiting() {
    const auto api = std::make_shared<FakeV4l2>();
    TestService service(make_v4l2_platform(api));
    for (int round = 0; round < 200; ++round) {
        const auto session = start_with(service);
        if (round % 2 == 0) {
            wait_until([&]() { return service.snapshot().state == CaptureState::running; }, "It did not start.");
        }
        stop_all(service, *api, session);
    }
    service.destroy();
}

// Pictures that are always ready bring the next read as early as possible. None may get lost.
void test_fast_reads() {
    const auto api = std::make_shared<FakeV4l2>();
    TestService service(make_v4l2_platform(api));
    api->send_forever(kGrey);
    const auto session = start_with(service);
    // Only a standstill is a failure, not a slow computer.
    for (std::int64_t last{}; last < 2000;) {
        wait_until([&]() {
            const auto packet = service.take_latest();
            const bool newer = packet && packet->identity.sequence > last;
            last = newer ? packet->identity.sequence : last;
            return newer;
        }, "The pictures stopped.");
    }
    stop_all(service, *api, session);
}

void test_mjpeg() {
    const auto api = std::make_shared<FakeV4l2>();
    TestService service(make_v4l2_platform(api));
    api->formats = {{V4L2_PIX_FMT_MJPEG, {{16, 16, {{1, 30}}}}}};
#ifdef WEBCAM_WITH_JPEG
    const auto red = bytes(16 * 16 * 3, {255, 0, 0});
    unsigned char* jpeg{};
    unsigned long size{};
    auto* const encoder = tjInitCompress();
    CHECK_EQ(tjCompress2(encoder, reinterpret_cast<const unsigned char*>(red.data()), 16, 0, 16, TJPF_RGB, &jpeg,
                 &size, TJSAMP_422, 95, 0), 0);
    Picture good;
    good.data.assign(reinterpret_cast<const std::byte*>(jpeg), reinterpret_cast<const std::byte*>(jpeg) + size);
    tjFree(jpeg);
    tjDestroy(encoder);
    const auto session = start_with(service);
    auto damaged = good;
    damaged.data.resize(good.data.size() / 2);
    api->send(damaged);
    api->send(Picture{bytes(100, {1, 2, 3})});
    api->send(good);
    const auto packet = next_frame(service);
    CHECK_EQ(packet.identity.sequence, 1);
    const auto& pixels = packet.frame.pixels;
    CHECK(std::to_integer<int>(pixels[0]) > 250 && std::to_integer<int>(pixels[1]) < 5 && pixels[3] == std::byte{255});
    const auto format = *service.snapshot().format;
    CHECK(format.mode.format == CameraFormat::mjpeg && format.delivered == CameraFormat::rgb32);
    stop_all(service, *api, session);
#else
    static_cast<void>(start_with(service));
    CHECK(wait_for_failure(service, *api).message.find("No usable camera mode") != std::string::npos);
#endif
}

} // namespace

int main(int argc, char** argv) {
    const TestCase tests[] = {
        TestCase{"V4L2.Listing", test_listing},
        TestCase{"V4L2.Identity", test_identity},
        TestCase{"V4L2.Replaced", test_replaced},
        TestCase{"V4L2.ModeChoice", test_mode_choice},
        TestCase{"V4L2.Frames", test_frames},
        TestCase{"V4L2.Colour", test_colour},
        TestCase{"V4L2.Interlaced", test_interlaced},
        TestCase{"V4L2.DamagedFrames", test_damaged_frames},
        TestCase{"V4L2.Unplugged", test_unplugged},
        TestCase{"V4L2.StartFailures", test_start_failures},
        TestCase{"V4L2.StopWhileWaiting", test_stop_while_waiting},
        TestCase{"V4L2.FastReads", test_fast_reads},
        TestCase{"V4L2.Mjpeg", test_mjpeg}
    };
    return run_tests(tests, argc, argv);
}
