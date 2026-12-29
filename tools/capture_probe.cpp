// Shows that webcam_interface.dll works, using only its C interface.
// The camera stays off unless --cameras and a camera number are given.

#include "webcam_interface/capture_api.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

constexpr auto kListLimit = 15s;
constexpr auto kFirstFrameLimit = 15s;
constexpr auto kStopLimit = 10s;

struct Arguments {
    bool cameras{};
    bool list_only{};
    bool assume_progressive{};
    std::optional<std::uint32_t> device;
    int seconds{3};
};

int usage() {
    std::cout <<
        "capture_probe [--cameras] [--list] [--device NUMBER] [--seconds NUMBER] [--assume-progressive]\n"
        "Without options it shows the test pattern for 3 seconds. No camera is used.\n"
        "--cameras also lists cameras. To turn one on, add --device with its number from the list.\n";
    return EXIT_FAILURE;
}

std::optional<int> number(std::string_view text) {
    if (text.empty() || text.size() > 4 ||
        !std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        return std::nullopt;
    }
    return std::stoi(std::string{text});
}

std::optional<Arguments> read_arguments(int argc, char** argv) {
    Arguments result;
    for (int i = 1; i < argc; ++i) {
        const std::string_view name{argv[i]};
        const auto value = i + 1 < argc ? number(argv[i + 1]) : std::nullopt;
        if (name == "--cameras") {
            result.cameras = true;
        } else if (name == "--list") {
            result.list_only = true;
        } else if (name == "--assume-progressive") {
            result.assume_progressive = true;
        } else if (name == "--device" && value) {
            result.device = static_cast<std::uint32_t>(*value);
            ++i;
        } else if (name == "--seconds" && value && *value > 0) {
            result.seconds = *value;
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
            std::cout << "Listing devices took too long.\n";
            return false;
        }
    } while (catalog.state == WC_CATALOG_IN_PROGRESS);
    if (catalog.status.code != WC_OK) {
        fail(catalog.state == WC_CATALOG_READY ? "Listing cameras" : "Listing devices", catalog.status);
    }
    for (std::uint32_t i = 0; i < catalog.device_count; ++i) {
        wc_device device;
        wc_init_device(&device);
        if (wc_get_device(capture, catalog.catalog_id, i, &device, &error) != WC_OK) {
            return fail("Reading a device", error);
        }
        std::cout << "  " << i << ": " << device.name << '\n';
        devices.push_back(device);
    }
    return catalog.state == WC_CATALOG_READY && !devices.empty();
}

bool watch(wc_capture* capture, int seconds) {
    wc_error error;
    wc_init_error(&error);
    wc_status status;
    wc_init_status(&status);
    std::uint64_t frames{};
    std::int64_t first_ns{};
    std::int64_t last_ns{};
    std::int64_t oldest_age_ns{};
    std::int64_t last_sequence{};
    auto deadline = Clock::now() + kFirstFrameLimit;
    while (Clock::now() < deadline) {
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
                std::cout << "A frame was not valid.\n";
                return false;
            }
            if (frames++ == 0) {
                first_ns = info.receive_ns;
                deadline = Clock::now() + std::chrono::seconds(seconds);
                std::cout << "First frame: " << info.width << 'x' << info.height << '\n';
            }
            last_ns = info.receive_ns;
            last_sequence = info.sequence;
            oldest_age_ns = std::max(oldest_age_ns, age);
        } else {
            if (wc_get_status(capture, &status, &error) != WC_OK) {
                return fail("Reading the status", error);
            }
            if (status.error.code != WC_OK) {
                return fail("The capture", status.error);
            }
            std::this_thread::sleep_for(1ms);
        }
    }
    if (frames < 2) {
        std::cout << (frames == 0 ? "No frame arrived.\n" : "Only one frame arrived.\n");
        return false;
    }
    if (wc_get_status(capture, &status, &error) != WC_OK) {
        return fail("Reading the status", error);
    }
    if (status.has_format != 0) {
        const auto& format = status.format;
        std::cout << "Source: " << format.width << 'x' << format.height << ", " << name_of_format(format.camera_format);
        if (format.rate_denominator != 0) {
            std::cout << ", " << static_cast<double>(format.rate_numerator) / format.rate_denominator << " fps offered";
        }
        std::cout << '\n';
    }
    std::cout << "Frames: " << frames << " taken, " << status.frames_skipped << " skipped\n"
              << "Measured rate: " << static_cast<double>(frames - 1) * 1e9 / static_cast<double>(last_ns - first_ns) << " fps\n"
              << "Oldest frame when taken: " << static_cast<double>(oldest_age_ns) / 1e6 << " ms\n";
    return true;
}

bool close(wc_capture*& capture) {
    wc_error error;
    wc_init_error(&error);
    const auto begin = Clock::now();
    while (wc_try_destroy(&capture, &error) == WC_ERROR_BUSY) {
        if (Clock::now() - begin > kStopLimit) {
            std::cout << "Closing took too long, so the capture was left behind.\n";
            wc_retire(&capture);
            return false;
        }
        std::this_thread::sleep_for(5ms);
    }
    std::cout << "Closed after "
              << std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - begin).count() << " ms\n";
    return true;
}

} // namespace

int main(int argc, char** argv) {
    const auto arguments = read_arguments(argc, argv);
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
        // The pattern is last. A camera is used only when its number was given.
        const auto index = arguments->device.value_or(static_cast<std::uint32_t>(devices.size() - 1));
        if (index >= devices.size()) {
            std::cout << "There is no device " << index << ".\n";
            good = false;
        } else {
            std::cout << "Using: " << devices[index].name << '\n';
            wc_options options;
            wc_init_options(&options);
            options.assume_progressive = arguments->assume_progressive ? 1U : 0U;
            if (wc_start(capture, &devices[index].selection, &options, nullptr, &error) != WC_OK) {
                good = fail("Starting", error);
            } else {
                good = watch(capture, arguments->seconds);
            }
        }
    }
    good = close(capture) && good;
    std::cout << (good ? "OK\n" : "FAILED\n");
    return good ? EXIT_SUCCESS : EXIT_FAILURE;
}
