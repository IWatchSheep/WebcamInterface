// Tests the C interface with the library linked in statically and a fake camera.

#include "capture_api_layout.h"
#include "capture_test_support.hpp"
#include "process_runtime.hpp"

#include <cstdlib>
#include <cstring>
#include <new>

namespace {

// Makes one allocation of the current thread fail. Negative means never.
thread_local int g_allocations_until_failure = -1;

} // namespace

void* operator new(std::size_t size) {
    if (g_allocations_until_failure == 0) {
        g_allocations_until_failure = -1;
        throw std::bad_alloc{};
    }
    if (g_allocations_until_failure > 0) {
        --g_allocations_until_failure;
    }
    if (void* const memory = std::malloc(size == 0 ? 1 : size)) {
        return memory;
    }
    throw std::bad_alloc{};
}
// The default version would do the same. AddressSanitizer replaces it with its own, which does not match delete below.
void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
    try {
        return operator new(size);
    } catch (...) {
        return nullptr;
    }
}
void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, const std::nothrow_t&) noexcept { std::free(memory); }
void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }

namespace {

using namespace backend_test;

std::shared_ptr<CameraScript> g_script = std::make_shared<CameraScript>();

template <typename Struct>
Struct ready(void (*init)(Struct*)) {
    Struct value;
    init(&value);
    return value;
}

wc_error new_error() { return ready(wc_init_error); }

wc_capture* create() {
    const auto info = ready(wc_init_create_info);
    wc_capture* capture{};
    CHECK_EQ(wc_create(&info, &capture, nullptr), WC_OK);
    CHECK(capture != nullptr);
    return capture;
}

wc_catalog wait_for_list(wc_capture* capture, wc_enumerate_flags flags) {
    std::uint64_t id{};
    CHECK_EQ(wc_enumerate(capture, flags, &id, nullptr), WC_OK);
    auto catalog = ready(wc_init_catalog);
    wait_until([&]() {
        CHECK_EQ(wc_get_catalog(capture, &catalog, nullptr), WC_OK);
        return catalog.state != WC_CATALOG_IN_PROGRESS;
    }, "Listing did not finish.");
    CHECK_EQ(catalog.catalog_id, id);
    return catalog;
}

wc_device device_at(wc_capture* capture, const wc_catalog& catalog, std::uint32_t index) {
    auto device = ready(wc_init_device);
    CHECK_EQ(wc_get_device(capture, catalog.catalog_id, index, &device, nullptr), WC_OK);
    return device;
}

wc_status status_of(wc_capture* capture) {
    auto status = ready(wc_init_status);
    CHECK_EQ(wc_get_status(capture, &status, nullptr), WC_OK);
    return status;
}

wc_frame* wait_for_frame(wc_capture* capture) {
    wc_frame* frame{};
    wait_until([&]() { return wc_take_latest(capture, &frame, nullptr) == WC_OK; }, "No frame arrived.");
    return frame;
}

void destroy(wc_capture* capture) {
    wait_until([&]() { return wc_try_destroy(&capture, nullptr) == WC_OK; }, "The capture did not close.");
    CHECK(capture == nullptr);
}

void stop(wc_capture* capture) {
    CHECK_EQ(wc_stop(capture, nullptr), WC_OK);
    wait_until([&]() {
        const auto status = status_of(capture);
        return status.cleanup_confirmed == 1 && status.state == WC_STATE_IDLE;
    }, "The capture did not stop.");
}

// Every refusal must have a code and a text.
void refused(wc_result actual, wc_result expected, const wc_error& error) {
    CHECK_EQ(actual, expected);
    CHECK_EQ(error.code, expected);
    CHECK(error.message[0] != '\0');
}

// A program made for 1.0 gives the smaller size and has no room for more.
void test_old_struct_sizes() {
    auto* const capture = create();
    const auto catalog = wait_for_list(capture, WC_ENUMERATE_CAMERAS);
    struct {
        wc_device device;
        unsigned char guard[64];
    } memory;
    std::memset(&memory, 0xA5, sizeof(memory));
    constexpr std::uint32_t old_size = 288;
    memory.device.struct_size = old_size;
    CHECK_EQ(wc_get_device(capture, catalog.catalog_id, 0, &memory.device, nullptr), WC_OK);
    CHECK(memory.device.struct_size == old_size && memory.device.kind == WC_DEVICE_CAMERA);
    CHECK(std::strcmp(memory.device.name, "Fake camera") == 0);
    const auto* const bytes = reinterpret_cast<const unsigned char*>(&memory);
    for (std::size_t i = old_size; i < sizeof(memory); ++i) {
        CHECK_EQ(bytes[i], 0xA5);
    }
    for (const std::uint32_t size : {0U, old_size - 1U, old_size + 1U, old_size + 8U, 319U, 321U}) {
        memory.device.struct_size = size;
        auto error = new_error();
        refused(wc_get_device(capture, catalog.catalog_id, 0, &memory.device, &error),
            WC_ERROR_INVALID_ARGUMENT, error);
    }
    // Both published versions may create a capture, a newer one may not.
    for (const std::uint32_t minor : {0U, 1U, 2U}) {
        auto info = ready(wc_init_create_info);
        info.abi_version = (WC_ABI_MAJOR << 16U) | minor;
        wc_capture* other{};
        CHECK_EQ(wc_create(&info, &other, nullptr), minor <= 1U ? WC_OK : WC_ERROR_UNSUPPORTED);
        if (other != nullptr) {
            destroy(other);
        }
    }
    destroy(capture);
}

void test_device_identity() {
    const auto hex = [](const auto& bytes) {
        std::string text;
        for (const auto byte : bytes) {
            text += "0123456789abcdef"[byte >> 4U];
            text += "0123456789abcdef"[byte & 15U];
        }
        return text;
    };
    // Published SHA-256 examples, with one and with two blocks.
    const auto digest = [&hex](std::string_view text) { return hex(sha256(std::as_bytes(std::span{text}))); };
    CHECK_EQ(digest(""), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK_EQ(digest("abc"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK_EQ(digest("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
        "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");

    auto* const capture = create();
    auto catalog = wait_for_list(capture, WC_ENUMERATE_CAMERAS);
    const auto first = device_at(capture, catalog, 0);
    const auto second = device_at(capture, catalog, 1);
    const auto pattern = device_at(capture, catalog, 2);
    const auto same = [](const wc_device& left, const wc_device& right) {
        return std::memcmp(left.identity, right.identity, WC_IDENTITY_BYTES) == 0;
    };
    // Same name, different cameras.
    CHECK(std::strcmp(first.name, second.name) == 0);
    CHECK(!same(first, second) && !same(first, pattern) && !same(second, pattern));
    CHECK(hex(first.identity) != std::string(64, '0'));
    CHECK(first.identity_kind == WC_IDENTITY_DEVICE && pattern.identity_kind == WC_IDENTITY_DEVICE);
    // The same in another list and in another capture.
    catalog = wait_for_list(capture, WC_ENUMERATE_CAMERAS);
    CHECK(same(first, device_at(capture, catalog, 0)) && same(second, device_at(capture, catalog, 1)));
    destroy(capture);
    auto* const other = create();
    catalog = wait_for_list(other, WC_ENUMERATE_CAMERAS);
    CHECK(same(first, device_at(other, catalog, 0)) && same(pattern, device_at(other, catalog, 2)));
    destroy(other);
}

void test_session() {
    CHECK_EQ(wc_abi_version(), WC_ABI_VERSION);
    auto* const capture = create();
    auto status = status_of(capture);
    CHECK(status.state == WC_STATE_IDLE && status.session_id == 0 && status.kind == WC_DEVICE_NONE);
    CHECK(status.cleanup_confirmed == 1 && status.has_format == 0 && status.frame_age_ns == -1);

    const auto catalog = wait_for_list(capture, WC_ENUMERATE_CAMERAS);
    CHECK_EQ(catalog.device_count, 3U);
    CHECK_EQ(device_at(capture, catalog, 0).kind, WC_DEVICE_CAMERA);
    const auto pattern = device_at(capture, catalog, 2);
    CHECK_EQ(pattern.kind, WC_DEVICE_TEST_PATTERN);

    auto options = ready(wc_init_options);
    options.matrix = WC_MATRIX_BT601;
    options.chroma = WC_CHROMA_REPLICATE;
    std::int64_t session{};
    const auto before = wc_clock_now_ns();
    CHECK_EQ(wc_start(capture, &pattern.selection, &options, &session, nullptr), WC_OK);
    auto* frame = wait_for_frame(capture);
    auto info = ready(wc_init_frame_info);
    const std::uint8_t* pixels{};
    CHECK_EQ(wc_frame_view(frame, &info, &pixels, nullptr), WC_OK);
    CHECK(info.width == 640 && info.height == 480 && info.stride_bytes == 2560);
    CHECK_EQ(info.data_bytes, 640U * 480U * 4U);
    CHECK(info.pixel_format == WC_PIXEL_RGBA8 && info.transfer == WC_TRANSFER_SRGB);
    CHECK_EQ(info.transfer_origin, WC_ORIGIN_ASSUMED);
    CHECK(info.session_id == session && info.sequence >= 1);
    CHECK(info.receive_ns >= before && info.receive_ns <= wc_clock_now_ns());
    const auto* const red = pixels + 100U * info.stride_bytes + 440U * 4U;
    CHECK(red[0] == 254 && red[1] == 0 && red[2] == 0 && red[3] == 255);

    status = status_of(capture);
    CHECK(status.state == WC_STATE_RUNNING && status.session_id == session);
    CHECK(status.freshness == WC_FRESHNESS_FRESH && status.frame_age_ns >= 0);
    CHECK(status.kind == WC_DEVICE_TEST_PATTERN && status.has_format == 1);
    const auto& format = status.format;
    CHECK(format.kind == WC_DEVICE_TEST_PATTERN && format.width == 640 && format.height == 480);
    CHECK(format.rate_numerator == 30 && format.rate_denominator == 1);
    CHECK(format.camera_format == WC_CAMERA_FORMAT_YUY2 && format.delivered_format == WC_CAMERA_FORMAT_YUY2);
    CHECK(format.matrix == WC_MATRIX_BT601 && format.matrix_origin == WC_ORIGIN_CHOSEN);
    CHECK(format.range != 0 && format.range_origin != WC_ORIGIN_CHOSEN);
    CHECK_EQ(format.chroma, WC_CHROMA_REPLICATE);

    // The frame stays readable after stop and after the capture is gone, and from another thread.
    stop(capture);
    wc_frame* none = frame;
    CHECK_EQ(wc_take_latest(capture, &none, nullptr), WC_NO_NEW_FRAME);
    CHECK(none == nullptr);
    destroy(capture);
    wait_until([]() { return wc_retired_count() == 0; }, "The capture was not freed.");
    CHECK(red[0] == 254 && red[3] == 255);
    std::thread([frame]() { wc_frame_release(frame); }).join();
}

void test_invalid_inputs() {
    auto error = new_error();
    const auto info = ready(wc_init_create_info);
    auto* const poison = reinterpret_cast<wc_capture*>(std::uintptr_t{1});
    wc_capture* made = poison;
    refused(wc_create(nullptr, &made, &error), WC_ERROR_INVALID_ARGUMENT, error);
    CHECK(made == nullptr);
    refused(wc_create(&info, nullptr, &error), WC_ERROR_INVALID_ARGUMENT, error);
    auto bad_info = info;
    bad_info.struct_size -= 4;
    refused(wc_create(&bad_info, &made, &error), WC_ERROR_INVALID_ARGUMENT, error);
    bad_info = info;
    bad_info.reserved[1] = 1;
    refused(wc_create(&bad_info, &made, &error), WC_ERROR_INVALID_ARGUMENT, error);
    for (const std::uint32_t version : {0U, WC_ABI_VERSION + 1U, WC_ABI_VERSION + 0x10000U}) {
        bad_info = info;
        bad_info.abi_version = version;
        refused(wc_create(&bad_info, &made, &error), WC_ERROR_UNSUPPORTED, error);
        CHECK(made == nullptr);
    }

    auto catalog = ready(wc_init_catalog);
    auto device = ready(wc_init_device);
    auto status = ready(wc_init_status);
    auto frame_info = ready(wc_init_frame_info);
    wc_selection selection{1, 1};
    wc_frame* frame{};
    const std::uint8_t* pixels{};
    refused(wc_enumerate(nullptr, 0, nullptr, &error), WC_ERROR_INVALID_ARGUMENT, error);
    refused(wc_get_catalog(nullptr, &catalog, &error), WC_ERROR_INVALID_ARGUMENT, error);
    refused(wc_get_device(nullptr, 1, 0, &device, &error), WC_ERROR_INVALID_ARGUMENT, error);
    refused(wc_start(nullptr, &selection, nullptr, nullptr, &error), WC_ERROR_INVALID_ARGUMENT, error);
    refused(wc_stop(nullptr, &error), WC_ERROR_INVALID_ARGUMENT, error);
    refused(wc_get_status(nullptr, &status, &error), WC_ERROR_INVALID_ARGUMENT, error);
    refused(wc_take_latest(nullptr, &frame, &error), WC_ERROR_INVALID_ARGUMENT, error);
    refused(wc_frame_view(nullptr, &frame_info, &pixels, &error), WC_ERROR_INVALID_ARGUMENT, error);
    refused(wc_try_destroy(nullptr, &error), WC_ERROR_INVALID_ARGUMENT, error);
    wc_capture* empty{};
    refused(wc_try_destroy(&empty, &error), WC_ERROR_INVALID_ARGUMENT, error);
    wc_retire(nullptr);
    wc_retire(&empty);
    wc_frame_release(nullptr);

    auto* const capture = create();
    refused(wc_get_catalog(capture, nullptr, &error), WC_ERROR_INVALID_ARGUMENT, error);
    refused(wc_get_status(capture, nullptr, &error), WC_ERROR_INVALID_ARGUMENT, error);
    refused(wc_take_latest(capture, nullptr, &error), WC_ERROR_INVALID_ARGUMENT, error);
    refused(wc_enumerate(capture, 4U, nullptr, &error), WC_ERROR_INVALID_ARGUMENT, error);
    refused(wc_enumerate(capture, WC_ENUMERATE_DISPLAYS, nullptr, &error), WC_ERROR_UNSUPPORTED, error);
    refused(wc_enumerate(capture, WC_ENUMERATE_CAMERAS | WC_ENUMERATE_DISPLAYS, nullptr, &error),
        WC_ERROR_UNSUPPORTED, error);
    const auto listed = wait_for_list(capture, WC_ENUMERATE_PATTERN_ONLY);
    refused(wc_get_device(capture, listed.catalog_id, 0, nullptr, &error), WC_ERROR_INVALID_ARGUMENT, error);
    refused(wc_get_device(capture, listed.catalog_id, 1, &device, &error), WC_ERROR_INVALID_ARGUMENT, error);
    refused(wc_get_device(capture, listed.catalog_id + 1, 0, &device, &error), WC_ERROR_STALE_SELECTION, error);
    refused(wc_start(capture, nullptr, nullptr, nullptr, &error), WC_ERROR_INVALID_ARGUMENT, error);

    // A struct with the wrong size is refused and not touched.
    const auto untouched = [&error](auto value, auto call) {
        for (const int change : {-4, 4}) {
            auto wrong = value;
            std::memset(&wrong, 0x5A, sizeof(wrong));
            wrong.struct_size = static_cast<std::uint32_t>(static_cast<int>(sizeof(wrong)) + change);
            const auto copy = wrong;
            refused(call(&wrong), WC_ERROR_INVALID_ARGUMENT, error);
            CHECK(std::memcmp(&wrong, &copy, sizeof(wrong)) == 0);
        }
    };
    untouched(catalog, [&](auto* value) { return wc_get_catalog(capture, value, &error); });
    untouched(status, [&](auto* value) { return wc_get_status(capture, value, &error); });
    untouched(device, [&](auto* value) { return wc_get_device(capture, listed.catalog_id, 0, value, &error); });
    const auto pattern = device_at(capture, listed, 0).selection;
    CHECK_EQ(wc_start(capture, &pattern, nullptr, nullptr, nullptr), WC_OK);
    frame = wait_for_frame(capture);
    untouched(frame_info, [&](auto* value) { return wc_frame_view(frame, value, &pixels, &error); });
    refused(wc_frame_view(frame, nullptr, &pixels, &error), WC_ERROR_INVALID_ARGUMENT, error);
    refused(wc_frame_view(frame, &frame_info, nullptr, &error), WC_ERROR_INVALID_ARGUMENT, error);
    wc_frame_release(frame);
    stop(capture);

    // With an unusable error struct nothing is written and nothing happens.
    wc_error wrong;
    std::memset(&wrong, 0x5A, sizeof(wrong));
    const auto copy = wrong;
    CHECK_EQ(wc_start(capture, &pattern, nullptr, nullptr, &wrong), WC_ERROR_INVALID_ARGUMENT);
    CHECK(std::memcmp(&wrong, &copy, sizeof(wrong)) == 0);
    CHECK_EQ(status_of(capture).state, WC_STATE_IDLE);
    auto* kept = capture;
    CHECK_EQ(wc_try_destroy(&kept, &wrong), WC_ERROR_INVALID_ARGUMENT);
    CHECK(kept == capture);
    made = poison;
    CHECK_EQ(wc_create(&info, &made, &wrong), WC_ERROR_INVALID_ARGUMENT);
    CHECK(made == nullptr);
    destroy(capture);
}

void test_options() {
    auto* const capture = create();
    const auto catalog = wait_for_list(capture, WC_ENUMERATE_PATTERN_ONLY);
    const auto selection = device_at(capture, catalog, 0).selection;
    auto error = new_error();
    const auto try_with = [&](std::uint32_t wc_options::* field, std::uint32_t value, wc_result expected) {
        auto options = ready(wc_init_options);
        options.*field = value;
        refused(wc_start(capture, &selection, &options, nullptr, &error), expected, error);
        CHECK_EQ(status_of(capture).session_id, 0);
    };
    try_with(&wc_options::struct_size, 44, WC_ERROR_INVALID_ARGUMENT);
    try_with(&wc_options::matrix, 3, WC_ERROR_INVALID_ARGUMENT);
    try_with(&wc_options::range, 3, WC_ERROR_INVALID_ARGUMENT);
    try_with(&wc_options::chroma, 3, WC_ERROR_INVALID_ARGUMENT);
    try_with(&wc_options::assume_progressive, 2, WC_ERROR_INVALID_ARGUMENT);
    try_with(&wc_options::width, 1280, WC_ERROR_UNSUPPORTED);
    try_with(&wc_options::height, 720, WC_ERROR_UNSUPPORTED);
    try_with(&wc_options::rate_numerator, 60, WC_ERROR_UNSUPPORTED);
    try_with(&wc_options::rate_denominator, 1, WC_ERROR_UNSUPPORTED);
    for (int i = 0; i < 3; ++i) {
        auto options = ready(wc_init_options);
        options.reserved[i] = 1;
        refused(wc_start(capture, &selection, &options, nullptr, &error), WC_ERROR_INVALID_ARGUMENT, error);
    }
    destroy(capture);
}

void test_text() {
    // 254 letters, then a three-byte character that does not fit in 255 bytes.
    g_script->name = std::string(254, 'a') + "\xE2\x82\xAC";
    auto* const capture = create();
    auto catalog = wait_for_list(capture, WC_ENUMERATE_CAMERAS);
    auto device = device_at(capture, catalog, 0);
    CHECK_EQ(device.name_truncated, 1U);
    CHECK_EQ(std::strlen(device.name), 254U);
    g_script->name = std::string(252, 'a') + "\xE2\x82\xAC";
    catalog = wait_for_list(capture, WC_ENUMERATE_CAMERAS);
    device = device_at(capture, catalog, 0);
    CHECK_EQ(device.name_truncated, 0U);
    CHECK(g_script->name == device.name);
    g_script->name = "Fake camera";
    destroy(capture);
}

void test_busy_and_retire() {
    g_script->hang_at = Stage::listing;
    auto* capture = create();
    CHECK_EQ(wc_enumerate(capture, WC_ENUMERATE_CAMERAS, nullptr, nullptr), WC_OK);
    auto error = new_error();
    auto* kept = capture;
    refused(wc_try_destroy(&kept, &error), WC_ERROR_BUSY, error);
    CHECK(kept == capture);
    auto device = ready(wc_init_device);
    auto catalog = ready(wc_init_catalog);
    CHECK_EQ(wc_get_catalog(capture, &catalog, nullptr), WC_OK);
    CHECK_EQ(catalog.state, WC_CATALOG_IN_PROGRESS);
    refused(wc_get_device(capture, catalog.catalog_id, 0, &device, &error), WC_ERROR_BUSY, error);
    wc_retire(&capture);
    CHECK(capture == nullptr);
    CHECK_EQ(wc_retired_count(), 1U);
    auto* const other = create();
    refused(wc_enumerate(other, WC_ENUMERATE_CAMERAS, nullptr, &error), WC_ERROR_BUSY, error);
    g_script->hang_at = Stage::none;
    g_script->hold.release();
    wait_until([]() { return wc_retired_count() == 0; }, "The capture was not freed.");

    // Losing the camera is a background failure, not a failed call.
    auto listed = wait_for_list(other, WC_ENUMERATE_CAMERAS);
    const auto camera = device_at(other, listed, 0).selection;
    g_script->reading_error = static_cast<std::int32_t>(0xC00D3EA2U);
    CHECK_EQ(wc_start(other, &camera, nullptr, nullptr, nullptr), WC_OK);
    wait_until([&]() { return status_of(other).state == WC_STATE_ERROR; }, "The loss was not reported.");
    g_script->reading_error = 0;
    const auto lost = status_of(other);
    CHECK(lost.error.code == WC_ERROR_SOURCE_LOST && lost.cleanup_confirmed == 1);
    CHECK_EQ(lost.error.native_code, static_cast<std::int32_t>(0xC00D3EA2U));

    // The camera list fails, and the pattern is still offered.
    g_script->listing_error = -7;
    listed = wait_for_list(other, WC_ENUMERATE_CAMERAS);
    g_script->listing_error = 0;
    CHECK(listed.state == WC_CATALOG_READY && listed.device_count == 1);
    CHECK(listed.status.code == WC_ERROR_CAPTURE_FAILED && listed.status.native_code == -7);
    destroy(other);
}

// Fails every single allocation of every call once. The call must report it and work afterwards.
void test_allocation_failures() {
#if defined(_ITERATOR_DEBUG_LEVEL) && _ITERATOR_DEBUG_LEVEL != 0
    // Visual Studio's debug containers allocate even in constructors that are declared noexcept, so
    // an injected failure would end the program there. CTest reports this case as skipped.
    std::cout << "[SKIP] Injected allocation failures need a build without debug containers.\n";
    return;
#else
    auto error = new_error();
    int failures{};
    const auto each_allocation = [&](auto call, auto recover) {
        for (int n = 0; n < 200; ++n) {
            error = new_error();
            g_allocations_until_failure = n;
            const wc_result result = call();
            const bool reached = g_allocations_until_failure == -1;
            g_allocations_until_failure = -1;
            if (!reached) {
                CHECK(result >= 0);
                return;
            }
            // Some helpers survive a failed allocation on their own, so success is allowed too.
            if (result < 0) {
                ++failures;
                CHECK(error.message[0] != '\0');
                CHECK_EQ(error.code, result);
            }
            recover(result);
        }
        CHECK(!"The call never stopped allocating.");
    };
    const auto info = ready(wc_init_create_info);
    wc_capture* capture{};
    each_allocation([&]() { return wc_create(&info, &capture, &error); },
        [&](wc_result result) {
            CHECK((result == WC_OK) == (capture != nullptr));
            wc_retire(&capture);
        });

    for (const auto flags : {WC_ENUMERATE_PATTERN_ONLY, WC_ENUMERATE_CAMERAS}) {
        auto* fresh = create();
        each_allocation([&]() { return wc_enumerate(fresh, flags, nullptr, &error); },
            [&](wc_result) {
                wc_retire(&fresh); // A fresh one, so that creating the sources can fail as well
                wait_until([]() { return wc_retired_count() == 0; }, "A capture was not freed.");
                fresh = create();
            });
        wc_retire(&fresh);
    }
    wait_until([]() { return wc_retired_count() == 0; }, "A capture was not freed.");

    const auto catalog = wait_for_list(capture, WC_ENUMERATE_CAMERAS);
    auto same = ready(wc_init_catalog);
    auto device = ready(wc_init_device);
    auto status = ready(wc_init_status);
    const auto nothing = [](wc_result) {};
    each_allocation([&]() { return wc_get_catalog(capture, &same, &error); }, nothing);
    CHECK_EQ(same.device_count, 3U);
    each_allocation([&]() { return wc_get_device(capture, catalog.catalog_id, 0, &device, &error); }, nothing);
    for (const std::uint32_t index : {0U, 2U}) {
        const auto selection = device_at(capture, catalog, index).selection;
        each_allocation([&]() { return wc_start(capture, &selection, nullptr, nullptr, &error); },
            [&](wc_result) {
                CHECK_EQ(wc_stop(capture, nullptr), WC_OK);
                wait_until([&]() {
                    const auto now = status_of(capture);
                    return now.cleanup_confirmed == 1 &&
                        (now.state == WC_STATE_IDLE || now.state == WC_STATE_ERROR);
                }, "It did not stop.");
            });
        each_allocation([&]() { return wc_get_status(capture, &status, &error); }, nothing);
        wc_frame_release(wait_for_frame(capture));
        if (index == 0U) {
            stop(capture);
        }
    }
    each_allocation([&]() {
        wc_frame* frame{};
        const auto result = wc_take_latest(capture, &frame, &error);
        wc_frame_release(frame);
        return result;
    }, nothing);
    // Failures lost no frame place: all of them can still be held.
    std::vector<wc_frame*> held;
    while (held.size() < WC_MAX_HELD_FRAMES) {
        held.push_back(wait_for_frame(capture));
    }
    wc_frame* extra{};
    refused(wc_take_latest(capture, &extra, &error), WC_ERROR_TOO_MANY_FRAMES, error);
    CHECK(extra == nullptr);
    for (auto* const frame : held) {
        wc_frame_release(frame);
    }
    destroy(capture);
    CHECK(failures > 20);
#endif
}

// A permanent camera failure must be seen even when there is no memory left at all.
void test_cleanup_query_without_memory() {
#if defined(_ITERATOR_DEBUG_LEVEL) && _ITERATOR_DEBUG_LEVEL != 0
    std::cout << "[SKIP] Injected allocation failures need a build without debug containers.\n";
#else
    const auto script = std::make_shared<CameraScript>();
    const auto source = make_service_source(SourceKind::camera, std::make_shared<ScriptedPlatform>(script));
    const auto check = [&](bool failed) {
        g_allocations_until_failure = 0;
        const bool finished = source->finished();
        const bool permanently_failed = source->permanently_failed();
        const bool allocated = g_allocations_until_failure == -1;
        g_allocations_until_failure = -1;
        CHECK(finished);
        CHECK_EQ(permanently_failed, failed);
        CHECK(!allocated);
    };
    check(false);
    for (const bool cleanup_fails : {false, true}) {
        script->listing_cleanup_fails = cleanup_fails;
        CHECK(source->enumerate(1));
        wait_until([&]() { return source->catalog().state != SourceCatalogState::in_progress; },
            "Listing did not finish.");
        check(cleanup_fails);
    }
    CHECK(source->enumerate(2).error == SourceError::restart_required);
#endif
}

} // namespace

webcam_interface::CaptureRuntime& webcam_interface::process_runtime() {
    static auto& runtime = new_runtime(scripted_config(g_script));
    return runtime;
}

int main(int argc, char** argv) {
    const TestCase tests[] = {
        TestCase{"API.Session", test_session},
        TestCase{"API.InvalidInputs", test_invalid_inputs},
        TestCase{"API.Options", test_options},
        TestCase{"API.Text", test_text},
        TestCase{"API.OldStructSizes", test_old_struct_sizes},
        TestCase{"API.DeviceIdentity", test_device_identity},
        TestCase{"API.BusyAndRetire", test_busy_and_retire},
        TestCase{"API.AllocationFailures", test_allocation_failures},
        TestCase{"API.CleanupQueryWithoutMemory", test_cleanup_query_without_memory}
    };
    return run_tests(tests, argc, argv);
}
