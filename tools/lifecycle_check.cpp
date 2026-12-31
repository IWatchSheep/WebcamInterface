// Repeats one part of a capture's life many times and counts the process's handles by type, its threads
// and its private memory after every round. It finds out where handles go when a camera is started again
// (test H2). Windows only. Not part of the SDK.
//
// Modes that turn no camera on:
//   pattern       this library with its test pattern: start, frames, stop, confirmed cleanup
//   com-mf        COM and Media Foundation started and shut down, nothing else
//   list          plain Media Foundation lists the cameras (MFEnumDeviceSources)
//   library-list  this library lists the cameras
// Modes that turn a camera on, chosen by its exact name with --camera. Run them only with permission:
//   open          plain Media Foundation creates the camera's source and shuts it down, reads nothing
//   sync          plain Media Foundation reads frames with a synchronous Source Reader
//   async         plain Media Foundation reads frames like this library: callback, same reader settings,
//                 Flush and its confirmation, then Shutdown
//   library       this library: start, frames, stop, confirmed cleanup, like capture_probe --repeat
//
// The plain modes use no code of this library, so they show whether a loss happens without it.
// Pictures are never shown, saved or sent.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include "handle_census.hpp"
#include "webcam_interface/capture_api.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <functional>
#include <iomanip>
#include <iostream>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;
using Microsoft::WRL::ComPtr;
using namespace std::chrono_literals;

constexpr auto kStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
constexpr auto kFrameLimit = 10s;
constexpr auto kStopLimit = 10s;
constexpr auto kListLimit = 30s;

enum class Mode { pattern, com_mf, list, library_list, open, sync, async, library };

struct Arguments {
    Mode mode{};
    int cycles{20};
    int frames{30};
    int settle_ms{500};
    int judge_from{5};
    std::optional<int> max_growth;
    bool persistent_mf{};
    bool assume_progressive{};
    std::wstring camera;
    GUID format{MFVideoFormat_YUY2};
    std::string format_name{"YUY2"};
};

bool uses_camera(Mode mode) {
    return mode == Mode::open || mode == Mode::sync || mode == Mode::async || mode == Mode::library;
}

int usage() {
    std::cout <<
        "lifecycle_check --mode MODE [--cycles NUMBER] [--camera \"NAME\"] [options]\n"
        "Without a camera:  pattern, com-mf, list, library-list\n"
        "With the camera called exactly NAME:  open, sync, async, library\n"
        "Options:\n"
        "  --cycles NUMBER        rounds, 1 to 1000, default 20\n"
        "  --frames NUMBER        frames per round, default 30\n"
        "  --settle MS            wait after each round before counting, default 500\n"
        "  --persistent-mf        start COM and Media Foundation once for the whole run\n"
        "  --from NUMBER          judge growth from this round to the last, default 5\n"
        "  --max-growth NUMBER    fail if handles grow by more than this from --from to the last round\n"
        "  --format YUY2|NV12|MJPG  camera format for open, sync and async, default YUY2\n"
        "  --assume-progressive   for library mode, as capture_probe\n"
        "Prints numbers only. Pictures are never shown, saved or sent.\n";
    return 2;
}

std::string narrow(const std::wstring& text) {
    if (text.empty()) {
        return {};
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size, nullptr, nullptr);
    return result;
}

std::optional<int> number(const std::wstring& text, int lowest, int highest) {
    try {
        std::size_t used{};
        const int value = std::stoi(text, &used);
        if (used == text.size() && value >= lowest && value <= highest) {
            return value;
        }
    } catch (...) {
    }
    return std::nullopt;
}

std::optional<Arguments> read_arguments(int argc, wchar_t** argv) {
    Arguments result;
    bool have_mode{};
    for (int index = 1; index < argc; ++index) {
        const std::wstring option = argv[index];
        const bool has_value = index + 1 < argc;
        auto value = [&]() { return std::wstring(argv[++index]); };
        if (option == L"--persistent-mf") {
            result.persistent_mf = true;
        } else if (option == L"--assume-progressive") {
            result.assume_progressive = true;
        } else if (!has_value) {
            return std::nullopt;
        } else if (option == L"--mode") {
            const auto name = value();
            const std::pair<const wchar_t*, Mode> modes[]{
                {L"pattern", Mode::pattern}, {L"com-mf", Mode::com_mf}, {L"list", Mode::list},
                {L"library-list", Mode::library_list}, {L"open", Mode::open}, {L"sync", Mode::sync},
                {L"async", Mode::async}, {L"library", Mode::library}};
            have_mode = false;
            for (const auto& [text, mode] : modes) {
                if (name == text) {
                    result.mode = mode;
                    have_mode = true;
                }
            }
            if (!have_mode) {
                return std::nullopt;
            }
        } else if (option == L"--camera") {
            result.camera = value();
        } else if (option == L"--format") {
            const auto name = value();
            if (name == L"YUY2") {
                result.format = MFVideoFormat_YUY2;
            } else if (name == L"NV12") {
                result.format = MFVideoFormat_NV12;
            } else if (name == L"MJPG") {
                result.format = MFVideoFormat_MJPG;
            } else {
                return std::nullopt;
            }
            result.format_name = narrow(name);
        } else {
            const std::pair<const wchar_t*, std::pair<int, int>> ranges[]{
                {L"--cycles", {1, 1000}}, {L"--frames", {1, 3000}}, {L"--settle", {0, 60000}},
                {L"--from", {1, 1000}}, {L"--max-growth", {0, 100000}}};
            std::optional<int> parsed;
            bool known{};
            for (const auto& [text, range] : ranges) {
                if (option == text) {
                    known = true;
                    parsed = number(value(), range.first, range.second);
                }
            }
            if (!known || !parsed) {
                return std::nullopt;
            }
            if (option == L"--cycles") {
                result.cycles = *parsed;
            } else if (option == L"--frames") {
                result.frames = *parsed;
            } else if (option == L"--settle") {
                result.settle_ms = *parsed;
            } else if (option == L"--from") {
                result.judge_from = *parsed;
            } else {
                result.max_growth = *parsed;
            }
        }
    }
    if (!have_mode || uses_camera(result.mode) == result.camera.empty()) {
        return std::nullopt;
    }
    return result;
}

bool failed(const char* step, HRESULT code) {
    if (SUCCEEDED(code)) {
        return false;
    }
    std::cout << step << " failed: 0x" << std::hex << static_cast<unsigned long>(code) << std::dec << '\n';
    return true;
}

// ---- Plain Media Foundation ----

// Runs `work` on a new thread, as this library runs each capture on a new owner thread. Unless COM and
// Media Foundation are kept started for the whole run, the thread starts and shuts them down itself.
bool on_new_thread(bool start_platform, const std::function<bool()>& work) {
    bool ok{};
    std::thread([&]() {
        if (failed("CoInitializeEx", CoInitializeEx(nullptr, COINIT_MULTITHREADED))) {
            return;
        }
        HRESULT started = S_OK;
        if (start_platform) {
            started = MFStartup(MF_VERSION);
            failed("MFStartup", started);
        }
        if (SUCCEEDED(started)) {
            ok = work();
            if (start_platform && failed("MFShutdown", MFShutdown())) {
                ok = false;
            }
        }
        CoUninitialize();
    }).join();
    return ok;
}

struct Activations {
    IMFActivate** items{};
    UINT32 count{};
    Activations() = default;
    Activations(const Activations&) = delete;
    Activations& operator=(const Activations&) = delete;
    ~Activations() {
        for (UINT32 index = 0; index < count; ++index) {
            items[index]->Release();
        }
        CoTaskMemFree(items);
    }
};

bool list_cameras(Activations& found) {
    ComPtr<IMFAttributes> wanted;
    return !failed("Preparing the list", MFCreateAttributes(&wanted, 1)) &&
        !failed("Preparing the list", wanted->SetGUID(
            MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID)) &&
        !failed("MFEnumDeviceSources", MFEnumDeviceSources(wanted.Get(), &found.items, &found.count));
}

std::wstring text_of(IMFActivate* item, REFGUID key) {
    wchar_t* value{};
    UINT32 length{};
    if (FAILED(item->GetAllocatedString(key, &value, &length))) {
        return {};
    }
    std::wstring result(value, length);
    CoTaskMemFree(value);
    return result;
}

// Never guesses: only a name that exactly one camera has is used.
std::optional<std::wstring> link_of(const std::wstring& name) {
    Activations found;
    if (!list_cameras(found)) {
        return std::nullopt;
    }
    std::optional<std::wstring> link;
    int matches{};
    for (UINT32 index = 0; index < found.count; ++index) {
        if (text_of(found.items[index], MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME) == name) {
            ++matches;
            link = text_of(found.items[index], MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK);
        }
    }
    if (matches != 1 || !link || link->empty()) {
        std::cout << (matches == 0 ? "No camera has exactly this name.\n" : "More than one camera has this name.\n");
        return std::nullopt;
    }
    return link;
}

// Opens the source as this library does: by the camera's link, not through its activation object.
ComPtr<IMFMediaSource> open_source(const std::wstring& link) {
    ComPtr<IMFAttributes> attributes;
    ComPtr<IMFMediaSource> source;
    if (failed("Preparing the source", MFCreateAttributes(&attributes, 2)) ||
        failed("Preparing the source", attributes->SetGUID(
            MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID)) ||
        failed("Preparing the source", attributes->SetString(
            MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, link.c_str())) ||
        failed("MFCreateDeviceSource", MFCreateDeviceSource(attributes.Get(), &source))) {
        return {};
    }
    return source;
}

bool shut_down(ComPtr<IMFMediaSource>& source) {
    const HRESULT result = source->Shutdown();
    source.Reset();
    return !failed("IMFMediaSource::Shutdown", result);
}

// Chooses the largest picture in the wanted format, then the highest rate.
bool choose_type(IMFSourceReader* reader, const GUID& format) {
    ComPtr<IMFMediaType> best;
    UINT64 best_area{};
    double best_rate{};
    for (DWORD index = 0;; ++index) {
        ComPtr<IMFMediaType> type;
        if (FAILED(reader->GetNativeMediaType(kStream, index, &type))) {
            break;
        }
        GUID subtype{};
        UINT32 width{};
        UINT32 height{};
        UINT32 numerator{};
        UINT32 denominator{1};
        type->GetGUID(MF_MT_SUBTYPE, &subtype);
        MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &width, &height);
        MFGetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, &numerator, &denominator);
        const UINT64 area = static_cast<UINT64>(width) * height;
        const double rate = denominator == 0 ? 0.0 : static_cast<double>(numerator) / denominator;
        if (subtype == format && (area > best_area || (area == best_area && rate > best_rate))) {
            best = type;
            best_area = area;
            best_rate = rate;
        }
    }
    if (!best) {
        std::cout << "The camera does not offer this format.\n";
        return false;
    }
    return !failed("SetCurrentMediaType", reader->SetCurrentMediaType(kStream, nullptr, best.Get()));
}

std::atomic<long> g_callbacks_alive{};

class ReaderCallback final : public IMFSourceReaderCallback {
public:
    explicit ReaderCallback(int wanted)
        : wanted_(wanted),
          frames_done_(CreateEventW(nullptr, TRUE, FALSE, nullptr)),
          flushed_(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {
        ++g_callbacks_alive;
    }
    ~ReaderCallback() {
        CloseHandle(frames_done_);
        CloseHandle(flushed_);
        --g_callbacks_alive;
    }
    ReaderCallback(const ReaderCallback&) = delete;
    ReaderCallback& operator=(const ReaderCallback&) = delete;

    // Borrowed, not owned, so there is no reference cycle. Set before the first read.
    void use_reader(IMFSourceReader* reader) { reader_ = reader; }
    bool wait_for_frames() const { return WaitForSingleObject(frames_done_, ms(kFrameLimit)) == WAIT_OBJECT_0 && !failed_; }
    bool wait_for_flush() const { return WaitForSingleObject(flushed_, ms(kStopLimit)) == WAIT_OBJECT_0; }
    int frames() const { return frames_.load(); }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** object) override {
        if (object == nullptr) {
            return E_POINTER;
        }
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IMFSourceReaderCallback)) {
            *object = static_cast<IMFSourceReaderCallback*>(this);
            AddRef();
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(++references_); }
    ULONG STDMETHODCALLTYPE Release() override {
        const long left = --references_;
        if (left == 0) {
            delete this;
        }
        return static_cast<ULONG>(left);
    }
    HRESULT STDMETHODCALLTYPE OnReadSample(HRESULT status, DWORD, DWORD flags, LONGLONG, IMFSample* sample) override {
        if (FAILED(status) || (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_ENDOFSTREAM)) != 0) {
            failed_ = true;
            SetEvent(frames_done_);
            return S_OK;
        }
        if (sample != nullptr && ++frames_ >= wanted_) {
            SetEvent(frames_done_);
            return S_OK;
        }
        if (FAILED(reader_->ReadSample(kStream, 0, nullptr, nullptr, nullptr, nullptr))) {
            failed_ = true;
            SetEvent(frames_done_);
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnFlush(DWORD) override {
        SetEvent(flushed_);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnEvent(DWORD, IMFMediaEvent*) override { return S_OK; }

private:
    static DWORD ms(Clock::duration time) {
        return static_cast<DWORD>(std::chrono::duration_cast<std::chrono::milliseconds>(time).count());
    }
    std::atomic<long> references_{1};
    const int wanted_;
    std::atomic<int> frames_{};
    std::atomic<bool> failed_{};
    IMFSourceReader* reader_{};
    HANDLE frames_done_;
    HANDLE flushed_;
};

// The same reader settings as this library, with or without its asynchronous callback.
ComPtr<IMFSourceReader> make_reader(IMFMediaSource* source, IMFSourceReaderCallback* callback) {
    ComPtr<IMFAttributes> attributes;
    ComPtr<IMFSourceReader> reader;
    if (failed("Preparing the reader", MFCreateAttributes(&attributes, 4)) ||
        (callback != nullptr &&
         failed("Preparing the reader", attributes->SetUnknown(MF_SOURCE_READER_ASYNC_CALLBACK, callback))) ||
        failed("Preparing the reader", attributes->SetUINT32(MF_SOURCE_READER_DISCONNECT_MEDIASOURCE_ON_SHUTDOWN, TRUE)) ||
        failed("Preparing the reader", attributes->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, FALSE)) ||
        failed("Preparing the reader", attributes->SetUINT32(MF_READWRITE_DISABLE_CONVERTERS, TRUE)) ||
        failed("MFCreateSourceReaderFromMediaSource",
            MFCreateSourceReaderFromMediaSource(source, attributes.Get(), &reader)) ||
        failed("Deselecting streams", reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE)) ||
        failed("Selecting the video stream", reader->SetStreamSelection(kStream, TRUE))) {
        return {};
    }
    return reader;
}

bool cycle_open(const std::wstring& link) {
    auto source = open_source(link);
    return source && shut_down(source);
}

bool cycle_sync(const std::wstring& link, const Arguments& arguments) {
    auto source = open_source(link);
    if (!source) {
        return false;
    }
    bool ok{};
    {
        auto reader = make_reader(source.Get(), nullptr);
        if (reader && choose_type(reader.Get(), arguments.format)) {
            int frames{};
            const auto deadline = Clock::now() + kFrameLimit;
            ok = true;
            while (ok && frames < arguments.frames) {
                DWORD flags{};
                ComPtr<IMFSample> sample;
                const HRESULT result = reader->ReadSample(kStream, 0, nullptr, &flags, nullptr, &sample);
                ok = !failed("ReadSample", result) &&
                    (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_ENDOFSTREAM)) == 0 && Clock::now() < deadline;
                frames += sample ? 1 : 0;
            }
            if (!ok) {
                std::cout << "Frames: " << frames << " of " << arguments.frames << '\n';
            }
        }
    }
    return shut_down(source) && ok;
}

bool cycle_async(const std::wstring& link, const Arguments& arguments) {
    auto source = open_source(link);
    if (!source) {
        return false;
    }
    bool ok{};
    {
        ComPtr<ReaderCallback> callback;
        callback.Attach(new ReaderCallback(arguments.frames));
        auto reader = make_reader(source.Get(), callback.Get());
        if (reader && choose_type(reader.Get(), arguments.format)) {
            callback->use_reader(reader.Get());
            if (!failed("ReadSample", reader->ReadSample(kStream, 0, nullptr, nullptr, nullptr, nullptr))) {
                ok = callback->wait_for_frames();
                if (!ok) {
                    std::cout << "Frames: " << callback->frames() << " of " << arguments.frames << '\n';
                }
            }
            // As this library stops: Flush, wait for its confirmation, then let go of the reader.
            if (failed("Flush", reader->Flush(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS))) ||
                !callback->wait_for_flush()) {
                std::cout << "The flush was not confirmed.\n";
                ok = false;
            }
        }
    }
    return shut_down(source) && ok;
}

// ---- This library ----

struct Library {
    wc_capture* capture{};
    wc_device device{};
};

bool library_failed(const char* step, wc_result result, const wc_error& error) {
    if (result == WC_OK) {
        return false;
    }
    std::cout << step << " failed: " << result << ", Windows code 0x" << std::hex
              << static_cast<unsigned long>(error.native_code) << std::dec << ", " << error.message << '\n';
    return true;
}

bool library_list(wc_capture* capture, bool cameras, std::vector<wc_device>* devices) {
    wc_error error;
    wc_init_error(&error);
    if (library_failed("Listing", wc_enumerate(
            capture, cameras ? WC_ENUMERATE_CAMERAS : WC_ENUMERATE_PATTERN_ONLY, nullptr, &error), error)) {
        return false;
    }
    wc_catalog catalog;
    wc_init_catalog(&catalog);
    const auto deadline = Clock::now() + kListLimit;
    do {
        std::this_thread::sleep_for(5ms);
        if (library_failed("Reading the list", wc_get_catalog(capture, &catalog, &error), error)) {
            return false;
        }
        if (Clock::now() > deadline) {
            std::cout << "Listing took too long.\n";
            return false;
        }
    } while (catalog.state == WC_CATALOG_IN_PROGRESS);
    for (std::uint32_t index = 0; devices != nullptr && index < catalog.device_count; ++index) {
        wc_device device;
        wc_init_device(&device);
        if (library_failed("Reading a device", wc_get_device(capture, catalog.catalog_id, index, &device, &error), error)) {
            return false;
        }
        devices->push_back(device);
    }
    return catalog.state == WC_CATALOG_READY;
}

bool library_prepare(Library& library, const Arguments& arguments) {
    wc_error error;
    wc_init_error(&error);
    wc_create_info info;
    wc_init_create_info(&info);
    if (library_failed("Creating", wc_create(&info, &library.capture, &error), error)) {
        return false;
    }
    if (arguments.mode == Mode::library_list) {
        return true;
    }
    std::vector<wc_device> devices;
    if (!library_list(library.capture, arguments.mode == Mode::library, &devices)) {
        return false;
    }
    const auto wanted = narrow(arguments.camera);
    int matches{};
    for (const auto& device : devices) {
        const bool fits = arguments.mode == Mode::library
            ? device.kind == WC_DEVICE_CAMERA && device.name_truncated == 0 && wanted == device.name
            : device.kind == WC_DEVICE_TEST_PATTERN;
        if (fits) {
            library.device = device;
            ++matches;
        }
    }
    if (matches != 1) {
        std::cout << (matches == 0 ? "No device fits.\n" : "More than one camera has this name.\n");
        return false;
    }
    return true;
}

bool library_wait_until_stopped(wc_capture* capture) {
    wc_error error;
    wc_init_error(&error);
    wc_status status;
    wc_init_status(&status);
    const auto deadline = Clock::now() + kStopLimit;
    for (;;) {
        if (library_failed("Reading the status", wc_get_status(capture, &status, &error), error)) {
            return false;
        }
        if (status.cleanup_confirmed != 0 && (status.state == WC_STATE_IDLE || status.state == WC_STATE_ERROR)) {
            return true;
        }
        if (Clock::now() > deadline) {
            std::cout << "Stopping took too long.\n";
            return false;
        }
        std::this_thread::sleep_for(1ms);
    }
}

bool library_cycle(Library& library, const Arguments& arguments) {
    wc_error error;
    wc_init_error(&error);
    wc_options options;
    wc_init_options(&options);
    options.assume_progressive = arguments.assume_progressive ? 1U : 0U;
    if (library_failed("Starting", wc_start(library.capture, &library.device.selection, &options, nullptr, &error), error)) {
        return false;
    }
    int frames{};
    bool ok = true;
    const auto deadline = Clock::now() + kFrameLimit;
    while (ok && frames < arguments.frames) {
        wc_frame* frame{};
        const auto taken = wc_take_latest(library.capture, &frame, &error);
        if (taken == WC_OK) {
            ++frames;
            wc_frame_release(frame);
            continue;
        }
        wc_status status;
        wc_init_status(&status);
        if (taken != WC_NO_NEW_FRAME || wc_get_status(library.capture, &status, &error) != WC_OK ||
            status.state == WC_STATE_ERROR || Clock::now() > deadline) {
            std::cout << "Frames: " << frames << " of " << arguments.frames << ". " << status.error.message << '\n';
            ok = false;
        }
        std::this_thread::sleep_for(2ms);
    }
    if (library_failed("Stopping", wc_stop(library.capture, &error), error)) {
        return false;
    }
    return library_wait_until_stopped(library.capture) && ok;
}

bool library_close(Library& library) {
    wc_error error;
    wc_init_error(&error);
    const auto deadline = Clock::now() + kStopLimit;
    while (library.capture != nullptr) {
        const auto result = wc_try_destroy(&library.capture, &error);
        if (result == WC_OK) {
            return true;
        }
        if (result != WC_ERROR_BUSY || Clock::now() > deadline) {
            library_failed("Closing", result, error);
            wc_retire(&library.capture);
            return false;
        }
        std::this_thread::sleep_for(5ms);
    }
    return true;
}

// ---- Report ----

double megabytes(std::uint64_t bytes) {
    return static_cast<double>(bytes) / (1024.0 * 1024.0);
}

const char* mode_name(Mode mode) {
    switch (mode) {
    case Mode::pattern: return "pattern";
    case Mode::com_mf: return "com-mf";
    case Mode::list: return "list";
    case Mode::library_list: return "library-list";
    case Mode::open: return "open";
    case Mode::sync: return "sync";
    case Mode::async: return "async";
    case Mode::library: return "library";
    }
    return "?";
}

int run(const Arguments& arguments) {
    const bool through_library =
        arguments.mode == Mode::pattern || arguments.mode == Mode::library || arguments.mode == Mode::library_list;
    std::cout << "Mode " << mode_name(arguments.mode) << ", " << arguments.cycles << " rounds, "
              << (through_library
                      ? (arguments.persistent_mf ? "the library starts COM and Media Foundation itself, and this "
                                                   "program also keeps them started for the whole run"
                                                 : "the library starts COM and Media Foundation itself")
                      : (arguments.persistent_mf ? "COM and Media Foundation started once for the whole run"
                                                 : "COM and Media Foundation started for each round"))
              << ", " << arguments.settle_ms << " ms settling";
    if (uses_camera(arguments.mode)) {
        std::cout << ", camera \"" << narrow(arguments.camera) << '"';
        if (arguments.mode != Mode::library) {
            std::cout << ", " << arguments.format_name;
        }
    }
    std::cout << '\n';

    const auto before = take_handle_census();
    std::cout << "Before: " << before.handles << " handles, " << before.threads << " threads, "
              << std::fixed << std::setprecision(2) << megabytes(before.private_bytes) << " MB private\n";

    // Kept started by this thread for the whole run, if wanted. Rounds still run on their own threads.
    bool platform_held{};
    if (arguments.persistent_mf) {
        platform_held = !failed("CoInitializeEx", CoInitializeEx(nullptr, COINIT_MULTITHREADED));
        if (!platform_held || failed("MFStartup", MFStartup(MF_VERSION))) {
            return 1;
        }
    }
    const bool per_round = !arguments.persistent_mf;

    // Everything that happens once is done before the rounds, so the rounds show only what repeats.
    std::wstring link;
    Library library;
    const bool raw_camera = arguments.mode == Mode::open || arguments.mode == Mode::sync || arguments.mode == Mode::async;
    bool prepared = true;
    if (raw_camera) {
        prepared = on_new_thread(true, [&]() {
            const auto found = link_of(arguments.camera);
            if (found) {
                link = *found;
            }
            return found.has_value();
        });
    } else if (arguments.mode == Mode::pattern || arguments.mode == Mode::library || arguments.mode == Mode::library_list) {
        prepared = library_prepare(library, arguments);
    }
    if (!prepared) {
        library_close(library);
        return 1;
    }
    const auto after_setup = take_handle_census();
    std::cout << "After setup: " << after_setup.handles << " handles, " << after_setup.threads << " threads\n";

    std::vector<HandleCensus> rounds;
    bool all_ok = true;
    for (int round = 1; round <= arguments.cycles; ++round) {
        bool ok{};
        switch (arguments.mode) {
        case Mode::com_mf:
            ok = on_new_thread(per_round, []() { return true; });
            break;
        case Mode::list:
            ok = on_new_thread(per_round, []() { Activations found; return list_cameras(found); });
            break;
        case Mode::open:
            ok = on_new_thread(per_round, [&]() { return cycle_open(link); });
            break;
        case Mode::sync:
            ok = on_new_thread(per_round, [&]() { return cycle_sync(link, arguments); });
            break;
        case Mode::async:
            ok = on_new_thread(per_round, [&]() { return cycle_async(link, arguments); });
            break;
        case Mode::library_list:
            ok = library_list(library.capture, true, nullptr);
            break;
        case Mode::pattern:
        case Mode::library:
            ok = library_cycle(library, arguments);
            break;
        }
        const auto right_after = take_handle_census();
        std::this_thread::sleep_for(std::chrono::milliseconds(arguments.settle_ms));
        rounds.push_back(take_handle_census());
        const auto& now = rounds.back();
        const auto& previous = rounds.size() > 1 ? rounds[rounds.size() - 2] : after_setup;
        const auto change = static_cast<long long>(now.handles) - static_cast<long long>(previous.handles);
        std::cout << "Round " << round << (ok ? "" : " FAILED") << ": " << right_after.handles << " handles at once, "
                  << now.handles << " after settling (" << (change >= 0 ? "+" : "") << change << "), "
                  << now.threads << " threads, " << megabytes(now.private_bytes) << " MB private";
        if (arguments.mode == Mode::async) {
            std::cout << ", callbacks alive " << g_callbacks_alive.load();
        }
        std::cout << "\n  changed: " << describe_type_changes(previous, now) << '\n';
        all_ok = all_ok && ok;
    }

    const bool closed = library.capture == nullptr || library_close(library);
    if (platform_held) {
        failed("MFShutdown", MFShutdown());
        CoUninitialize();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(arguments.settle_ms));
    const auto at_end = take_handle_census();

    const int from = std::min(arguments.judge_from, arguments.cycles);
    const auto& judged = rounds[static_cast<std::size_t>(from - 1)];
    const auto& last = rounds.back();
    const auto growth = static_cast<long long>(last.handles) - static_cast<long long>(judged.handles);
    std::cout << "\nRound " << from << " to " << arguments.cycles << ": " << (growth >= 0 ? "+" : "") << growth
              << " handles";
    if (arguments.cycles > from) {
        std::cout << ", " << std::setprecision(2) << static_cast<double>(growth) / (arguments.cycles - from)
                  << " per round";
    }
    std::cout << ", " << std::showpos << megabytes(last.private_bytes) - megabytes(judged.private_bytes)
              << std::noshowpos << " MB private\n";
    std::cout << "After closing everything: " << at_end.handles << " handles, " << at_end.threads << " threads\n";
    if (!last.types_complete) {
        std::cout << "Some handles closed while they were counted, so the type list may be a little off.\n";
    }

    const std::string judged_title = "Round " + std::to_string(from);
    const char* titles[]{"Before", "Setup", "Round 1", judged_title.c_str(), "Last round", "Closed"};
    const HandleCensus columns[]{before, after_setup, rounds.front(), judged, last, at_end};
    std::cout << "\nChange = last round minus round " << from << '\n';
    print_handle_types(titles, columns, 5, 3);
    std::cout << '\n';
    print_handle_types(titles, columns, 6, 0);
    std::cout << "(Change in this table = after closing minus before)\n";

    const bool within = !arguments.max_growth || growth <= *arguments.max_growth;
    if (!within) {
        std::cout << "Handles grew by more than " << *arguments.max_growth << ".\n";
    }
    const bool good = all_ok && closed && within;
    std::cout << (good ? "OK" : "FAILED") << '\n';
    return good ? 0 : 1;
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    const auto arguments = read_arguments(argc, argv);
    if (!arguments) {
        return usage();
    }
    try {
        return run(*arguments);
    } catch (const std::exception& problem) {
        std::cout << "Stopped: " << problem.what() << '\n';
        return 1;
    }
}
