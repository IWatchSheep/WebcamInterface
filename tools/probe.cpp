#include "probe.hpp"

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

struct Arguments {
    bool cameras{};
    bool list_only{};
    bool assume_progressive{};
    std::optional<std::string> camera;
    int seconds{3};
};

int usage() {
    std::cout <<
        "capture_probe [--cameras] [--list] [--camera \"NAME\"] [--seconds NUMBER] [--assume-progressive]\n"
        "Without options it shows the test pattern for 3 seconds. No camera is used.\n"
        "--cameras also lists cameras, but leaves them off.\n"
        "--camera turns on the camera with exactly this name from the list.\n";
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
    return result;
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
        std::cout << ", Windows code 0x" << std::hex << static_cast<std::uint32_t>(error.native_code) << std::dec;
    }
    std::cout << ")\n";
    return false;
}

bool fail(const char* message) {
    std::cout << message << '\n';
    return false;
}

bool list_devices(wc_capture* capture, bool cameras, std::vector<wc_device>& devices) {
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
        std::cout << "  " << (device.kind == WC_DEVICE_CAMERA ? "Camera: " : "") << device.name << '\n';
        devices.push_back(device);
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

bool watch(wc_capture* capture, int seconds) {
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
    const auto first_deadline = Clock::now() + kFirstFrameLimit;
    while (frames == 0 || last_ns < end_ns) {
        wc_frame* frame{};
        const auto taken = wc_take_latest(capture, &frame, &error);
        if (taken < 0) {
            return fail("Taking a frame", error);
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
                return fail("A frame was not valid.");
            }
            if (frames++ == 0) {
                first_ns = info.receive_ns;
                end_ns = wc_clock_now_ns() + std::chrono::nanoseconds(std::chrono::seconds(seconds)).count();
                std::cout << "First frame: " << info.width << 'x' << info.height << '\n';
            } else {
                longest_gap_ns = std::max(longest_gap_ns, info.receive_ns - last_ns);
            }
            last_ns = info.receive_ns;
            last_sequence = info.sequence;
            oldest_age_ns = std::max(oldest_age_ns, age);
            continue;
        }
        if (wc_get_status(capture, &status, &error) != WC_OK) {
            return fail("Reading the status", error);
        }
        if (!healthy(status)) {
            return false;
        }
        if (frames == 0 && Clock::now() > first_deadline) {
            return fail("No frame arrived.");
        }
        if (frames != 0 && wc_clock_now_ns() > end_ns + std::chrono::nanoseconds(kLastFrameLimit).count()) {
            return fail("The frames stopped arriving.");
        }
        std::this_thread::sleep_for(1ms);
    }
    if (wc_get_status(capture, &status, &error) != WC_OK) {
        return fail("Reading the status", error);
    }
    if (!healthy(status)) {
        return false;
    }
    if (status.state != WC_STATE_RUNNING || status.freshness != WC_FRESHNESS_FRESH) {
        return fail("The capture was not running with fresh frames at the end.");
    }
    if (status.has_format != 0) {
        const auto& format = status.format;
        std::cout << "Source: " << format.width << 'x' << format.height << ", " << name_of_format(format.camera_format);
        if (format.rate_denominator != 0) {
            std::cout << ", " << static_cast<double>(format.rate_numerator) / format.rate_denominator << " fps offered";
        }
        std::cout << '\n';
    }
    // The last frame arrived at least a second after the first, so this never divides by 0.
    std::cout << "Frames: " << frames << " taken, " << status.frames_skipped << " skipped\n"
              << "Measured rate: " << static_cast<double>(frames - 1) * 1e9 / static_cast<double>(last_ns - first_ns) << " fps\n"
              << "Longest gap between frames: " << static_cast<double>(longest_gap_ns) / 1e6 << " ms\n"
              << "Oldest frame when taken: " << static_cast<double>(oldest_age_ns) / 1e6 << " ms\n";
    return true;
}

} // namespace

bool close_capture(wc_capture*& capture) {
    wc_error error;
    wc_init_error(&error);
    const auto begin = Clock::now();
    for (;;) {
        const auto result = wc_try_destroy(&capture, &error);
        if (result == WC_OK) {
            std::cout << "Closed after "
                      << std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - begin).count() << " ms\n";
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
            wc_options options;
            wc_init_options(&options);
            options.assume_progressive = arguments->assume_progressive ? 1U : 0U;
            // The selection belongs to the list above, so it cannot mean another camera.
            good = wc_start(capture, &device->selection, &options, nullptr, &error) == WC_OK
                ? watch(capture, arguments->seconds)
                : fail("Starting", error);
        }
    }
    good = close_capture(capture) && good;
    std::cout << (good ? "OK\n" : "FAILED\n");
    return good ? EXIT_SUCCESS : EXIT_FAILURE;
}
