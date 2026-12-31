#include "probe.hpp"

#include "closing.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <string_view>
#include <thread>

namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

constexpr auto kListLimit = 15s;
constexpr auto kFirstFrameLimit = 15s;
// After the chosen time one more frame must arrive, to prove that the source still delivers.
constexpr auto kLastFrameLimit = 2s;
constexpr auto kStopLimit = 10s;
// Time for the person at the computer to plug the camera in again.
constexpr auto kReturnLimit = 60s;
// The limit of test H5, from the system's first notice about the camera. Changing it needs the Author's approval.
constexpr auto kListedLimit = 15s;
// The library may list a camera a moment before the notice about it is delivered.
constexpr auto kNoticeLimit = 2s;
constexpr auto kUseInterval = 10s;
// The limits of test H7. Changing them needs the Author's approval.
constexpr double kMostMegabytesGained = 5;
constexpr double kMostHandlesGained = 10;

struct Arguments {
    bool cameras{};
    bool list_only{};
    bool assume_progressive{};
    bool wait_for_return{};
    int repeat{1};
    std::optional<std::string> camera;
    int seconds{3};
};

int usage() {
    std::cout <<
        "capture_probe [--cameras] [--list] [--camera \"NAME\"] [--seconds NUMBER] [--assume-progressive]\n"
        "              [--repeat NUMBER | --wait-for-return]\n"
        "Without options it shows the test pattern for 3 seconds. No camera is used.\n"
        "--cameras also lists cameras, but leaves them off.\n"
        "--camera turns on the camera with exactly this name from the list.\n"
        "--repeat starts and stops that many times in this one process.\n"
        "--wait-for-return expects you to unplug the camera while it runs and to plug it in again.\n";
    return EXIT_FAILURE;
}

std::optional<int> number(std::string_view text) {
    if (text.empty() || text.size() > 4 ||
        !std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        return std::nullopt;
    }
    return std::stoi(std::string{text});
}

std::optional<Arguments> read_arguments(const std::vector<std::string>& arguments) {
    Arguments result;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const auto& name = arguments[i];
        const std::string value = i + 1 < arguments.size() ? arguments[i + 1] : std::string{};
        if (name == "--cameras") {
            result.cameras = true;
        } else if (name == "--list") {
            result.list_only = true;
        } else if (name == "--assume-progressive") {
            result.assume_progressive = true;
        } else if (name == "--wait-for-return") {
            result.wait_for_return = true;
        } else if (name == "--repeat" && number(value).value_or(0) > 0) {
            result.repeat = *number(value);
            ++i;
        } else if (name == "--camera" && !value.empty()) {
            result.cameras = true;
            result.camera = value;
            ++i;
        } else if (name == "--seconds" && number(value).value_or(0) > 0) {
            result.seconds = *number(value);
            ++i;
        } else {
            return std::nullopt;
        }
    }
    // The test pattern cannot be unplugged, and one run either repeats or waits.
    if (result.wait_for_return && (!result.camera || result.repeat != 1)) {
        return std::nullopt;
    }
    return result;
}

double megabytes(std::uint64_t bytes) { return static_cast<double>(bytes) / (1024.0 * 1024.0); }

// Measures the process every 10 seconds and prints one line a minute.
class LongRun {
public:
    explicit LongRun(int seconds) : begin_(Clock::now()), next_(begin_ + kUseInterval) {
        samples_.reserve(static_cast<std::size_t>(seconds) / 10U + 4U); // So measuring does not use more and more
    }
    void look(std::uint64_t frames) {
        if (Clock::now() < next_) {
            return;
        }
        next_ += kUseInterval;
        const std::chrono::duration<double> time = Clock::now() - begin_;
        samples_.push_back({time.count() / 60, process_use()});
        if (samples_.size() % 6 != 0) {
            return;
        }
        const auto& use = samples_.back().use;
        std::cout << "Minute " << samples_.size() / 6 << ": "
                  << static_cast<double>(frames - frames_) / (time.count() - printed_) << " fps, " << use.handles
                  << " handles, " << megabytes(use.private_bytes) << " MB private memory\n" << std::flush;
        frames_ = frames;
        printed_ = time.count();
    }
    [[nodiscard]] bool good() const {
        const auto verdict = judge_use(samples_);
        if (verdict.judged) {
            std::cout << "Growth, last 5 minutes against minutes 5 to 10: " << verdict.megabytes_gained << " MB, "
                      << verdict.handles_gained << " handles\n";
        }
        return verdict.good;
    }

private:
    Clock::time_point begin_;
    Clock::time_point next_;
    std::vector<UseSample> samples_;
    std::uint64_t frames_{};
    double printed_{};
};

void print_use(const char* when) {
    const auto use = process_use();
    std::cout << "Process " << when << ": " << use.handles << " handles, " << megabytes(use.private_bytes)
              << " MB private memory\n";
}

const char* name_of_format(std::uint32_t format) {
    switch (format) {
    case WC_CAMERA_FORMAT_RGB32: return "RGB32";
    case WC_CAMERA_FORMAT_YUY2: return "YUY2";
    case WC_CAMERA_FORMAT_NV12: return "NV12";
    case WC_CAMERA_FORMAT_MJPEG: return "MJPEG";
    default: return "another format";
    }
}

bool fail(const char* step, const wc_error& error) {
    std::cout << step << " failed: " << error.message << " (result " << error.code;
    if (error.native_code != 0) {
#ifdef _WIN32
        std::cout << ", Windows code 0x" << std::hex << static_cast<std::uint32_t>(error.native_code) << std::dec;
#else
        std::cout << ", Linux error " << -error.native_code;
#endif
    }
    std::cout << ")\n";
    return false;
}

bool fail(const char* message) {
    std::cout << message << '\n';
    return false;
}

// With `problem`, nothing is printed and an incomplete list is not a failure: the caller asks again later.
bool list_devices(
    wc_capture* capture, bool cameras, std::vector<wc_device>& devices, wc_error* problem = nullptr) {
    wc_error error;
    wc_init_error(&error);
    if (wc_enumerate(capture, cameras ? WC_ENUMERATE_CAMERAS : WC_ENUMERATE_PATTERN_ONLY, nullptr, &error) != WC_OK) {
        return fail("Listing devices", error);
    }
    wc_catalog catalog;
    wc_init_catalog(&catalog);
    const auto deadline = Clock::now() + kListLimit;
    do {
        std::this_thread::sleep_for(5ms);
        if (wc_get_catalog(capture, &catalog, &error) != WC_OK) {
            return fail("Reading the device list", error);
        }
        if (Clock::now() > deadline) {
            return fail("Listing devices took too long.");
        }
    } while (catalog.state == WC_CATALOG_IN_PROGRESS);
    for (std::uint32_t i = 0; i < catalog.device_count; ++i) {
        wc_device device;
        wc_init_device(&device);
        if (wc_get_device(capture, catalog.catalog_id, i, &device, &error) != WC_OK) {
            return fail("Reading a device", error);
        }
        if (problem == nullptr) {
            std::cout << "  " << (device.kind == WC_DEVICE_CAMERA ? "Camera: " : "") << device.name << '\n';
        }
        devices.push_back(device);
    }
    if (problem != nullptr) {
        *problem = catalog.status;
        return true;
    }
    if (catalog.status.code != WC_OK) {
        return fail("Listing some of the devices", catalog.status);
    }
    return catalog.state == WC_CATALOG_READY;
}

// Never guesses: a camera is chosen only by a name that exactly one camera in this list has.
const wc_device* choose(const std::vector<wc_device>& devices, const std::optional<std::string>& camera) {
    const wc_device* found{};
    for (const auto& device : devices) {
        if (camera ? device.kind != WC_DEVICE_CAMERA || *camera != device.name
                   : device.kind != WC_DEVICE_TEST_PATTERN) {
            continue;
        }
        if (camera && device.name_truncated != 0) {
            fail("The name of this camera is too long to be sure that it is the right one.");
            return nullptr;
        }
        if (found != nullptr) {
            fail("Several cameras have this name, so the right one is not certain. Unplug the others.");
            return nullptr;
        }
        found = &device;
    }
    if (found == nullptr) {
        fail(camera ? "There is no camera with this name." : "The test pattern is not in the list.");
    }
    return found;
}

struct Watched {
    bool good{};
    bool lost{}; // The camera was reported as lost after it had sent frames
    std::int64_t last_ns{};
};

// Whether the session still works. Before the first frame, having none yet is fine.
bool healthy(const wc_status& status) {
    if (status.error.code != WC_OK) {
        return fail("The capture", status.error);
    }
    if (status.state != WC_STATE_STARTING && status.state != WC_STATE_RUNNING) {
        return fail("The capture ended by itself.");
    }
    if (status.freshness == WC_FRESHNESS_STALE) {
        return fail("The frames stopped arriving.");
    }
    return true;
}

// Runs until the time is over or something fails. The time starts with the first frame.
Watched watch(wc_capture* capture, int seconds) {
    wc_error error;
    wc_init_error(&error);
    wc_status status;
    wc_init_status(&status);
    std::uint64_t frames{};
    std::int64_t first_ns{};
    std::int64_t last_ns{};
    std::int64_t longest_gap_ns{};
    std::int64_t oldest_age_ns{};
    std::int64_t last_sequence{};
    std::int64_t end_ns{}; // Known once the first frame is here
    const auto failed = [&last_ns](const auto&... reason) {
        fail(reason...);
        return Watched{false, false, last_ns};
    };
    const auto begin = Clock::now();
    LongRun long_run(seconds);
    const auto first_deadline = begin + kFirstFrameLimit;
    while (frames == 0 || last_ns < end_ns) {
        long_run.look(frames);
        wc_frame* frame{};
        const auto taken = wc_take_latest(capture, &frame, &error);
        if (taken < 0) {
            return failed("Taking a frame", error);
        }
        if (taken == WC_OK) {
            wc_frame_info info;
            wc_init_frame_info(&info);
            const std::uint8_t* pixels{};
            const auto viewed = wc_frame_view(frame, &info, &pixels, &error);
            const auto age = wc_clock_now_ns() - info.receive_ns;
            const bool valid = viewed == WC_OK && pixels != nullptr && info.width > 0 && info.height > 0 &&
                info.stride_bytes >= info.width * 4U &&
                info.data_bytes == static_cast<std::uint64_t>(info.stride_bytes) * info.height &&
                pixels[3] == 255 && pixels[info.data_bytes - 1] == 255 && info.sequence > last_sequence;
            wc_frame_release(frame);
            if (!valid) {
                return failed("A frame was not valid.");
            }
            if (frames++ == 0) {
                first_ns = info.receive_ns;
                end_ns = wc_clock_now_ns() + std::chrono::nanoseconds(std::chrono::seconds(seconds)).count();
                std::cout << "First frame: " << info.width << 'x' << info.height << ", "
                          << std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - begin).count()
                          << " ms after the start\n";
            } else {
                longest_gap_ns = std::max(longest_gap_ns, info.receive_ns - last_ns);
            }
            last_ns = info.receive_ns;
            last_sequence = info.sequence;
            oldest_age_ns = std::max(oldest_age_ns, age);
            continue;
        }
        if (wc_get_status(capture, &status, &error) != WC_OK) {
            return failed("Reading the status", error);
        }
        if (!healthy(status)) {
            const bool lost = frames != 0 && status.error.code == WC_ERROR_SOURCE_LOST;
            if (lost) {
                std::cout << "Reported as lost " << static_cast<double>(wc_clock_now_ns() - last_ns) / 1e6
                          << " ms after the last frame\n";
            }
            return {false, lost, last_ns};
        }
        if (frames == 0 && Clock::now() > first_deadline) {
            return failed("No frame arrived.");
        }
        if (frames != 0 && wc_clock_now_ns() > end_ns + std::chrono::nanoseconds(kLastFrameLimit).count()) {
            return failed("The frames stopped arriving.");
        }
        std::this_thread::sleep_for(1ms);
    }
    if (wc_get_status(capture, &status, &error) != WC_OK) {
        return failed("Reading the status", error);
    }
    if (!healthy(status)) {
        return {false, frames != 0 && status.error.code == WC_ERROR_SOURCE_LOST, last_ns};
    }
    if (status.state != WC_STATE_RUNNING || status.freshness != WC_FRESHNESS_FRESH) {
        return failed("The capture was not running with fresh frames at the end.");
    }
    const double rate = static_cast<double>(frames - 1) * 1e9 / static_cast<double>(last_ns - first_ns);
    double offered{};
    if (status.has_format != 0) {
        const auto& format = status.format;
        std::cout << "Source: " << format.width << 'x' << format.height << ", " << name_of_format(format.camera_format);
        if (format.rate_denominator != 0) {
            offered = static_cast<double>(format.rate_numerator) / format.rate_denominator;
            std::cout << ", " << offered << " fps offered";
        }
        std::cout << '\n';
    }
    // The last frame arrived at least a second after the first, so this never divides by 0.
    std::cout << "Frames: " << frames << " taken, " << status.frames_skipped << " skipped\n"
              << "Measured rate: " << rate << " fps";
    if (offered > 0) {
        std::cout << ", " << 100 * rate / offered << " % of the offered rate";
    }
    std::cout << '\n'
              << "Longest gap between frames: " << static_cast<double>(longest_gap_ns) / 1e6 << " ms\n"
              << "Oldest frame when taken: " << static_cast<double>(oldest_age_ns) / 1e6 << " ms\n";
    if (!long_run.good()) {
        return failed("The process used more and more memory or handles.");
    }
    return {true, false, last_ns};
}

// Waits until the library confirms that the session is over, so that a new one may start.
bool wait_until_stopped(wc_capture* capture) {
    wc_error error;
    wc_init_error(&error);
    wc_status status;
    wc_init_status(&status);
    const auto begin = Clock::now();
    for (;;) {
        if (wc_get_status(capture, &status, &error) != WC_OK) {
            return fail("Reading the status", error);
        }
        if (status.cleanup_confirmed != 0 && (status.state == WC_STATE_IDLE || status.state == WC_STATE_ERROR)) {
            std::cout << "Stopped after "
                      << std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - begin).count() << " ms\n";
            return true;
        }
        if (Clock::now() - begin > kStopLimit) {
            return fail("Stopping took too long.");
        }
        std::this_thread::sleep_for(1ms);
    }
}

Watched run_once(wc_capture* capture, const wc_device& device, const Arguments& arguments, int seconds) {
    wc_error error;
    wc_init_error(&error);
    wc_options options;
    wc_init_options(&options);
    options.assume_progressive = arguments.assume_progressive ? 1U : 0U;
    // The selection belongs to the newest list, so it cannot mean another camera.
    if (wc_start(capture, &device.selection, &options, nullptr, &error) != WC_OK) {
        fail("Starting", error);
        return {};
    }
    return watch(capture, seconds);
}

bool stop(wc_capture* capture) {
    wc_error error;
    wc_init_error(&error);
    return wc_stop(capture, &error) == WC_OK ? wait_until_stopped(capture) : fail("Stopping", error);
}

bool run_repeatedly(wc_capture* capture, const wc_device& device, const Arguments& arguments) {
    for (int round = 1; round <= arguments.repeat; ++round) {
        std::cout << "Round " << round << " of " << arguments.repeat << '\n';
        if (!run_once(capture, device, arguments, arguments.seconds).good || !stop(capture)) {
            return false;
        }
        print_use(("after round " + std::to_string(round)).c_str());
    }
    return true;
}

long long milliseconds(Clock::duration time) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(time).count();
}

bool uncertain(const char* reason) {
    std::cout << "MEASUREMENT UNCERTAIN: " << reason << '\n';
    return false;
}

// How long the library needed after the system reported the camera. Returns false if that was too long or is not certain.
bool judge_return(
    const DeviceWatch* watch, const std::optional<CameraLinks>& links, Clock::time_point asked, Clock::time_point listed) {
    std::cout << "Listed again " << milliseconds(listed - asked) << " ms after the request, including your own time\n";
    if (watch == nullptr) {
        std::cout << "The time since the camera was plugged in is not measured on this system.\n";
        return true;
    }
    if (!links) {
        return uncertain("the system's notices cannot be matched to this one camera.");
    }
    std::optional<CameraReturn> back;
    for (const auto end = Clock::now() + kNoticeLimit;;) {
        back = find_return(watch->events(), *links);
        if ((back && back->complete) || Clock::now() >= end) {
            break;
        }
        std::this_thread::sleep_for(5ms);
    }
    if (!back) {
        return uncertain("the system did not report that this camera came back.");
    }
    const auto needed = std::max(listed - back->first, Clock::duration::zero());
    std::cout << "First notice from the system " << milliseconds(back->first - asked) << " ms after the request, about the camera itself "
              << milliseconds(back->camera - back->first) << " ms later\n";
    if (!back->complete) {
        return uncertain("the notice about the camera's USB device is missing, so the time may have begun earlier.");
    }
    const bool met = needed <= kListedLimit;
    if (!back->steady) {
        std::cout << "The camera came and went more than once. The time begins with the first return.\n";
        if (!met) {
            return uncertain("it is not known which return the library answered.");
        }
    }
    std::cout << "Listed again " << milliseconds(needed) << " ms after the first notice, limit " << milliseconds(kListedLimit)
              << " ms: " << (met ? "MET" : "NOT MET") << '\n' << std::flush;
    return met;
}

// The camera is unplugged and plugged in again by hand, without a restart of this process.
bool run_until_return(wc_capture* capture, const wc_device& device, const Arguments& arguments) {
    // The name is not enough to turn a camera on again without asking: another one may have the same name.
    if (device.identity_kind == WC_IDENTITY_UNKNOWN) {
        return fail("The system does not say enough about this camera to recognise it again.");
    }
    // Before the camera is turned on: without the notices, the test could not be judged.
    const auto watch = watch_devices();
    if (can_watch_devices() && !watch) {
        return fail("The system does not report when devices come and go, so the test cannot be timed.");
    }
    // While the camera is still connected, so the system can say which names are its own.
    const auto links = watch ? watch->identify(device.identity) : std::nullopt;
    if (watch && !links) {
        std::cout << "This camera cannot be told apart in the system's notices. The test runs, but its time will be uncertain.\n";
    }
    if (device.identity_kind == WC_IDENTITY_PLACE) {
        std::cout << "This camera is recognised by its model and its port. Use the same port again.\n";
    }
    std::cout << "Unplug the camera within " << arguments.seconds << " seconds.\n" << std::flush;
    const auto first = run_once(capture, device, arguments, arguments.seconds);
    if (!first.lost) {
        return first.good ? fail("The camera was not unplugged.") : false;
    }
    if (!wait_until_stopped(capture)) {
        return false;
    }
    std::cout << "Now plug the camera in again.\n" << std::flush;
    const auto begin = Clock::now();
    bool gone{};
    bool stranger{};
    wc_error problem;
    wc_init_error(&problem);
    // If it came back late, there is still time to see how long the library needs.
    const auto waiting = [&]() {
        const auto back = links ? find_return(watch->events(), *links) : std::nullopt;
        return Clock::now() < std::max(begin + kReturnLimit, back ? back->first + 2 * kListedLimit : begin);
    };
    while (waiting()) {
        std::vector<wc_device> devices;
        if (!list_devices(capture, true, devices, &problem)) {
            return false;
        }
        const auto same = [&device](const wc_device& found) {
            return found.kind == WC_DEVICE_CAMERA && found.identity_kind == device.identity_kind &&
                std::equal(std::begin(found.identity), std::end(found.identity), std::begin(device.identity));
        };
        const auto returned = std::find_if(devices.begin(), devices.end(), same);
        const bool present = returned != devices.end();
        if (std::count_if(devices.begin(), devices.end(), same) > 1) {
            return fail("Several cameras look like this one, so the right one is not certain.");
        }
        if (!stranger && std::any_of(devices.begin(), devices.end(), [&](const wc_device& found) {
                return found.kind == WC_DEVICE_CAMERA && !same(found) && std::string_view{device.name} == found.name;
            })) {
            stranger = true;
            std::cout << "A camera with the same name is here, but it is another one or in another port. It stays off.\n"
                      << std::flush;
        }
        // The system may list the camera a moment longer than it exists.
        // A new camera may refuse access until the system has set its permissions.
        gone = gone || (!present && problem.code == WC_OK);
        if (present && gone) {
            const bool in_time = judge_return(watch.get(), links, begin, Clock::now());
            // Also after a late or unmeasured return: whether it works again is a result of its own.
            return run_once(capture, *returned, arguments, 3).good && in_time;
        }
        std::this_thread::sleep_for(100ms);
    }
    if (problem.code != WC_OK) {
        return fail("Listing some of the devices", problem);
    }
    if (stranger) {
        return fail("The same camera did not come back.");
    }
    return fail(gone ? "The camera did not come back." : "The camera never left the list.");
}

} // namespace

UseVerdict judge_use(std::span<const UseSample> samples) {
    UseVerdict result;
    if (samples.empty() || samples.back().minute < 15) {
        return result;
    }
    const double end = samples.back().minute;
    ProcessUse highest;
    double first_bytes{}, first_handles{}, first_count{}, last_bytes{}, last_count{};
    for (const auto& [minute, use] : samples) {
        if (minute >= 5 && minute < 10) {
            first_bytes += megabytes(use.private_bytes);
            first_handles += use.handles;
            ++first_count;
        } else if (minute >= end - 5) {
            last_bytes += megabytes(use.private_bytes);
            highest.handles = std::max(highest.handles, use.handles);
            ++last_count;
        }
    }
    if (first_count == 0 || last_count == 0) {
        return result;
    }
    result.judged = true;
    result.megabytes_gained = last_bytes / last_count - first_bytes / first_count;
    result.handles_gained = highest.handles - first_handles / first_count;
    result.good = result.megabytes_gained <= kMostMegabytesGained && result.handles_gained <= kMostHandlesGained;
    return result;
}

std::optional<CameraReturn> find_return(std::span<const DeviceEvent> events, const CameraLinks& links) {
    CameraReturn result{{}, {}, links.usb.empty(), true};
    bool camera_back{};
    bool any_back{};
    const auto look = [&](const std::wstring& link, bool camera) {
        int gone{};
        int came{};
        bool there = true;
        for (const auto& event : events) {
            if (event.link != link) {
                continue;
            }
            there = event.arrived;
            if (!event.arrived) {
                ++gone;
                continue;
            }
            ++came;
            if (gone == 0) {
                result.steady = false; // It came without having gone, so a notice is missing
                continue;
            }
            if (!any_back || event.time < result.first) {
                result.first = event.time;
            }
            any_back = true;
            if (camera && (!camera_back || event.time < result.camera)) {
                result.camera = event.time;
            }
            camera_back = camera_back || camera;
            result.complete = result.complete || !camera;
        }
        result.steady = result.steady && gone <= 1 && came <= 1;
        return there && gone > 0;
    };
    bool back{};
    for (const auto& link : links.camera) {
        back = look(link, true) || back;
    }
    if (!links.usb.empty()) {
        static_cast<void>(look(links.usb, false));
    }
    return back && camera_back ? std::optional{result} : std::nullopt;
}

bool close_capture(wc_capture*& capture) {
    wc_error error;
    wc_init_error(&error);
    const auto begin = Clock::now();
    const auto elapsed = [begin]() {
        return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - begin).count();
    };
    for (;;) {
        const auto result = wc_try_destroy(&capture, &error);
        if (result == WC_OK) {
            // The tests' limits for closing are about this moment: the camera is free from here on.
            std::cout << "Session closed after " << elapsed() << " ms\n";
            if (!wait_until_freed(kStopLimit)) {
                return fail("CLEANUP NOT CONFIRMED: the session is closed, but the library did not free the capture in time.");
            }
            std::cout << "Capture freed after " << elapsed() << " ms\n";
            return true;
        }
        if (result != WC_ERROR_BUSY) {
            fail("Closing", error);
        } else if (Clock::now() - begin > kStopLimit) {
            fail("Closing took too long, so the capture was left behind.");
        } else {
            std::this_thread::sleep_for(5ms);
            continue;
        }
        wc_retire(&capture);
        return false;
    }
}

int run_probe(const std::vector<std::string>& given) {
    const auto arguments = read_arguments(given);
    if (!arguments) {
        return usage();
    }
    const auto version = wc_abi_version();
    if ((version >> 16U) != WC_ABI_MAJOR || (version & 0xFFFFU) < WC_ABI_MINOR) {
        std::cout << "webcam_interface.dll has the wrong version.\n";
        return EXIT_FAILURE;
    }
    wc_error error;
    wc_init_error(&error);
    wc_create_info info;
    wc_init_create_info(&info);
    wc_capture* capture{};
    if (wc_create(&info, &capture, &error) != WC_OK) {
        fail("Creating a capture", error);
        return EXIT_FAILURE;
    }

    std::cout << "Devices:\n";
    std::vector<wc_device> devices;
    bool good = list_devices(capture, arguments->cameras, devices);
    if (good && !arguments->list_only) {
        const auto* const device = choose(devices, arguments->camera);
        good = device != nullptr;
        if (good) {
            std::cout << "Using: " << device->name << '\n';
            if (arguments->wait_for_return) {
                good = run_until_return(capture, *device, *arguments);
            } else if (arguments->repeat > 1) {
                good = run_repeatedly(capture, *device, *arguments);
            } else {
                print_use("before the start");
                good = run_once(capture, *device, *arguments, arguments->seconds).good;
                print_use("at the end, before closing");
            }
        }
    }
    if (close_capture(capture)) {
        print_use("after closing");
    } else {
        good = false;
    }
    std::cout << (good ? "OK\n" : "FAILED\n");
    return good ? EXIT_SUCCESS : EXIT_FAILURE;
}
