// Repeats one part of a capture's life many times and counts the process's handles by type, its threads
// and its private memory after every round. It finds out where handles go when a camera is started again
// (test H2). Windows only. A diagnostic, not part of the SDK.
//
// Modes that turn no camera on:
//   pattern       this library with its test pattern: start, frames, stop, confirmed cleanup
//   com-mf        COM and Media Foundation started and shut down, nothing else
//   list          plain Media Foundation lists the cameras (MFEnumDeviceSources)
//   library-list  this library lists the cameras
// Modes that turn a camera on. Run them only with permission, and under the watchdog script
// lifecycle_series.ps1, because a driver may block any call:
//   open          plain Media Foundation creates the camera's source and shuts it down, reads nothing
//   sync          plain Media Foundation reads frames with a synchronous Source Reader
//   async         plain Media Foundation reads frames the way this library's owner thread does
//   library       this library: start, frames, stop, confirmed cleanup, like capture_probe --repeat
//
// The plain modes use no code of this library, so they show whether a loss happens without it. The
// camera is chosen by its exact name and the mode by --format, --width, --height and --fps.
// Frame memory is locked and unlocked like the library does, but never read: pictures are never
// inspected, shown, saved or sent.
//
// A round that fails ends the run, so a camera in an unknown state is not used again. If cleanup cannot
// be confirmed, the objects that may still be in use are kept on purpose and never released.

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

#include "closing.hpp"
#include "handle_census.hpp"
#include "webcam_interface/capture_api.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <functional>
#include <iomanip>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;
using Microsoft::WRL::ComPtr;
using namespace std::chrono_literals;

constexpr auto kStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
constexpr auto kAllStreams = static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS);
constexpr auto kFrameLimit = 10s;
constexpr auto kStopLimit = 10s;
constexpr auto kListLimit = 30s;

enum class Mode { pattern, com_mf, list, library_list, open, sync, async, library };

// What a round left behind. `kept` means cleanup could not be confirmed and objects were kept on purpose.
enum class Outcome { ok, failed, kept };

struct Arguments {
    Mode mode{};
    int cycles{20};
    int frames{30};
    int settle_ms{500};
    int judge_from{5};
    std::optional<int> max_growth;
    bool persistent_mf{};
    bool persistent_com{}; // COM only: every round still starts and shuts down Media Foundation
    bool assume_progressive{};
    std::wstring camera;
    // The camera mode for open, sync and async. All four are needed for them.
    std::optional<GUID> subtype;
    std::string subtype_name;
    std::optional<int> width;
    std::optional<int> height;
    std::optional<int> fps;
};

bool uses_camera(Mode mode) {
    return mode == Mode::open || mode == Mode::sync || mode == Mode::async || mode == Mode::library;
}

bool plain_camera(Mode mode) {
    return mode == Mode::open || mode == Mode::sync || mode == Mode::async;
}

bool through_library(Mode mode) {
    return mode == Mode::pattern || mode == Mode::library || mode == Mode::library_list;
}

int usage() {
    std::cout <<
        "lifecycle_check --mode MODE [--cycles NUMBER] [--camera \"NAME\"] [options]\n"
        "Without a camera:  pattern, com-mf, list, library-list\n"
        "With the camera called exactly NAME:  open, sync, async, library\n"
        "  open, sync and async also need the mode: --format YUY2|NV12|MJPG --width W --height H --fps F\n"
        "  Use the mode this library chose, which capture_probe prints as \"Source:\".\n"
        "Options:\n"
        "  --cycles NUMBER        rounds, 1 to 1000, default 20\n"
        "  --frames NUMBER        frames per round, default 30\n"
        "  --settle MS            wait after each round before counting, default 500\n"
        "  --persistent-mf        keep COM and Media Foundation started for the whole run\n"
        "  --persistent-com       keep only COM started; each round starts Media Foundation itself\n"
        "  --from NUMBER          judge growth from this round to the last, default 5\n"
        "  --max-growth NUMBER    fail if handles grow by more than this from --from to the last round\n"
        "  --assume-progressive   for library mode, as capture_probe\n"
        "Exit code 0 OK, 1 failed, 2 wrong options, 3 measurements uncertain.\n"
        "Prints numbers only. Pictures are never inspected, shown, saved or sent.\n";
    return 2;
}

std::string narrow(const std::wstring& text) {
    if (text.empty()) {
        return {};
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (size <= 0) {
        return {};
    }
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
        if (option == L"--persistent-mf") {
            result.persistent_mf = true;
            continue;
        }
        if (option == L"--persistent-com") {
            result.persistent_com = true;
            continue;
        }
        if (option == L"--assume-progressive") {
            result.assume_progressive = true;
            continue;
        }
        if (index + 1 >= argc) {
            return std::nullopt;
        }
        const std::wstring value = argv[++index];
        if (option == L"--mode") {
            const std::pair<const wchar_t*, Mode> modes[]{
                {L"pattern", Mode::pattern}, {L"com-mf", Mode::com_mf}, {L"list", Mode::list},
                {L"library-list", Mode::library_list}, {L"open", Mode::open}, {L"sync", Mode::sync},
                {L"async", Mode::async}, {L"library", Mode::library}};
            have_mode = false;
            for (const auto& [text, mode] : modes) {
                if (value == text) {
                    result.mode = mode;
                    have_mode = true;
                }
            }
            if (!have_mode) {
                return std::nullopt;
            }
        } else if (option == L"--camera") {
            result.camera = value;
        } else if (option == L"--format") {
            if (value == L"YUY2") {
                result.subtype = MFVideoFormat_YUY2;
            } else if (value == L"NV12") {
                result.subtype = MFVideoFormat_NV12;
            } else if (value == L"MJPG") {
                result.subtype = MFVideoFormat_MJPG;
            } else {
                return std::nullopt;
            }
            result.subtype_name = narrow(value);
        } else {
            struct Range {
                const wchar_t* name;
                int lowest;
                int highest;
                std::optional<int>* target;
            };
            std::optional<int> cycles;
            std::optional<int> frames;
            std::optional<int> settle;
            std::optional<int> from;
            const Range ranges[]{
                {L"--cycles", 1, 1000, &cycles}, {L"--frames", 1, 3000, &frames}, {L"--settle", 0, 60000, &settle},
                {L"--from", 1, 1000, &from}, {L"--max-growth", 0, 100000, &result.max_growth},
                {L"--width", 1, 16384, &result.width}, {L"--height", 1, 16384, &result.height},
                {L"--fps", 1, 1000, &result.fps}};
            bool known{};
            for (const auto& range : ranges) {
                if (option == range.name) {
                    known = true;
                    *range.target = number(value, range.lowest, range.highest);
                    if (!*range.target) {
                        return std::nullopt;
                    }
                }
            }
            if (!known) {
                return std::nullopt;
            }
            result.cycles = cycles.value_or(result.cycles);
            result.frames = frames.value_or(result.frames);
            result.settle_ms = settle.value_or(result.settle_ms);
            result.judge_from = from.value_or(result.judge_from);
        }
    }
    if (!have_mode || uses_camera(result.mode) == result.camera.empty() ||
        (result.persistent_mf && result.persistent_com)) {
        return std::nullopt;
    }
    const bool mode_given = result.subtype && result.width && result.height && result.fps;
    if (plain_camera(result.mode) != mode_given) {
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

// A reference that is never given back, for an object that may still be in use.
void keep_forever(IUnknown* object) {
    if (object != nullptr) {
        object->AddRef();
    }
}

// ---- COM and Media Foundation ----

// Keeps COM and Media Foundation started on the thread that made it, and shuts down only what started.
class Platform {
public:
    Platform() = default;
    Platform(const Platform&) = delete;
    Platform& operator=(const Platform&) = delete;
    ~Platform() { static_cast<void>(finish()); }

    bool start(bool media_foundation) {
        com_ = !failed("CoInitializeEx", CoInitializeEx(nullptr, COINIT_MULTITHREADED));
        if (com_ && media_foundation) {
            mf_ = !failed("MFStartup", MFStartup(MF_VERSION));
            return mf_;
        }
        return com_;
    }

    // Leaves everything started, because something may still use it.
    void abandon() noexcept { com_ = mf_ = false; }

    // True if every shutdown that was needed succeeded.
    bool finish() {
        bool good = true;
        if (mf_) {
            good = !failed("MFShutdown", MFShutdown());
            mf_ = false;
        }
        if (com_) {
            CoUninitialize();
            com_ = false;
        }
        return good;
    }

private:
    bool com_{};
    bool mf_{};
};

// Runs `work` on a new thread, as this library runs each capture on a new owner thread. Unless COM and
// Media Foundation are kept started for the whole run, the thread starts and shuts them down itself.
Outcome on_new_thread(bool start_media_foundation, const std::function<Outcome()>& work) {
    Outcome outcome = Outcome::failed;
    std::thread([&]() {
        Platform platform;
        if (!platform.start(start_media_foundation)) {
            return;
        }
        outcome = work();
        if (outcome == Outcome::kept) {
            platform.abandon();
        } else if (!platform.finish()) {
            outcome = Outcome::failed;
        }
    }).join();
    return outcome;
}

// ---- Plain Media Foundation ----

struct Activations {
    IMFActivate** items{};
    UINT32 count{};
    Activations() = default;
    Activations(const Activations&) = delete;
    Activations& operator=(const Activations&) = delete;
    ~Activations() {
        for (UINT32 index = 0; index < count; ++index) {
            if (items[index] != nullptr) {
                items[index]->Release();
            }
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
        std::cout << (matches > 1 ? "More than one camera has this name.\n" : "No camera has exactly this name.\n");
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
            MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, link.c_str()))) {
        return {};
    }
    const HRESULT created = MFCreateDeviceSource(attributes.Get(), &source);
    if (FAILED(created)) {
        failed("MFCreateDeviceSource", created);
        if (source) {
            // A source returned with a failure must still be shut down, as the library does.
            source->Shutdown();
        }
        return {};
    }
    return source;
}

// Shuts the source down once. If that fails, the source is kept, as the library keeps it.
Outcome finish_source(ComPtr<IMFMediaSource>& source, Outcome so_far) {
    const HRESULT result = source->Shutdown();
    if (FAILED(result) && result != MF_E_SHUTDOWN) {
        failed("IMFMediaSource::Shutdown", result);
        std::cout << "The camera source is kept, because its shutdown was not confirmed.\n";
        keep_forever(source.Get());
        source.Reset();
        return Outcome::kept;
    }
    source.Reset();
    return so_far;
}

std::string subtype_text(const GUID& subtype) {
    if (subtype == MFVideoFormat_YUY2) {
        return "YUY2";
    }
    if (subtype == MFVideoFormat_NV12) {
        return "NV12";
    }
    if (subtype == MFVideoFormat_MJPG) {
        return "MJPG";
    }
    if (subtype == MFVideoFormat_RGB32) {
        return "RGB32";
    }
    std::ostringstream text;
    text << "0x" << std::hex << subtype.Data1;
    return text.str();
}

std::string scan_text(UINT32 mode) {
    switch (mode) {
    case MFVideoInterlace_Progressive: return "progressive";
    case MFVideoInterlace_FieldInterleavedUpperFirst:
    case MFVideoInterlace_FieldInterleavedLowerFirst:
    case MFVideoInterlace_FieldSingleUpper:
    case MFVideoInterlace_FieldSingleLower: return "interlaced";
    case MFVideoInterlace_MixedInterlaceOrProgressive: return "mixed";
    case MFVideoInterlace_Unknown: return "not stated";
    default: return "other (" + std::to_string(mode) + ")";
    }
}

std::string describe_type(IMFMediaType* type) {
    GUID subtype{};
    UINT32 width{};
    UINT32 height{};
    UINT32 numerator{};
    UINT32 denominator{};
    type->GetGUID(MF_MT_SUBTYPE, &subtype);
    MFGetAttributeSize(type, MF_MT_FRAME_SIZE, &width, &height);
    MFGetAttributeRatio(type, MF_MT_FRAME_RATE, &numerator, &denominator);
    const UINT32 scan = MFGetAttributeUINT32(type, MF_MT_INTERLACE_MODE, MFVideoInterlace_Unknown);
    std::ostringstream text;
    text << subtype_text(subtype) << ' ' << width << 'x' << height << ' ' << numerator << '/' << denominator
         << " fps, " << scan_text(scan);
    return text.str();
}

// Rounded as this library rounds a rate.
std::optional<std::uint64_t> rounded_rate(UINT32 numerator, UINT32 denominator) {
    if (numerator == 0 || denominator == 0) {
        return std::nullopt;
    }
    return (2U * std::uint64_t{numerator} + denominator) / (2U * std::uint64_t{denominator});
}

// Sets exactly the wanted mode as this library sets a mode: SetNativeMediaType with the camera's own
// type, then SetCurrentMediaType with only the output format. Returns what was negotiated, or nothing.
std::optional<std::string> set_mode(IMFSourceReader* reader, const Arguments& arguments) {
    ComPtr<IMFMediaType> chosen;
    for (DWORD index = 0;; ++index) {
        ComPtr<IMFMediaType> type;
        const HRESULT listed = reader->GetNativeMediaType(kStream, index, &type);
        if (listed == MF_E_NO_MORE_TYPES) {
            break;
        }
        if (failed("GetNativeMediaType", listed)) {
            return std::nullopt;
        }
        GUID subtype{};
        UINT32 width{};
        UINT32 height{};
        UINT32 numerator{};
        UINT32 denominator{};
        type->GetGUID(MF_MT_SUBTYPE, &subtype);
        MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &width, &height);
        MFGetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, &numerator, &denominator);
        if (subtype == *arguments.subtype && width == static_cast<UINT32>(*arguments.width) &&
            height == static_cast<UINT32>(*arguments.height) &&
            rounded_rate(numerator, denominator) == static_cast<std::uint64_t>(*arguments.fps)) {
            chosen = type;
            break;
        }
    }
    if (!chosen) {
        std::cout << "The camera does not offer " << arguments.subtype_name << ' ' << *arguments.width << 'x'
                  << *arguments.height << ' ' << *arguments.fps << " fps.\n";
        return std::nullopt;
    }
    ComPtr<IMFSourceReaderEx> reader_ex;
    ComPtr<IMFMediaType> requested;
    ComPtr<IMFMediaType> actual;
    DWORD changes{};
    if (failed("Query IMFSourceReaderEx", reader->QueryInterface(IID_PPV_ARGS(reader_ex.GetAddressOf()))) ||
        failed("SetNativeMediaType", reader_ex->SetNativeMediaType(kStream, chosen.Get(), &changes)) ||
        failed("MFCreateMediaType", MFCreateMediaType(&requested)) ||
        failed("Preparing the output", requested->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video)) ||
        failed("Preparing the output", requested->SetGUID(MF_MT_SUBTYPE, *arguments.subtype)) ||
        failed("SetCurrentMediaType", reader->SetCurrentMediaType(kStream, nullptr, requested.Get())) ||
        failed("GetCurrentMediaType", reader->GetCurrentMediaType(kStream, &actual))) {
        return std::nullopt;
    }
    return describe_type(actual.Get());
}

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
        failed("Deselecting streams", reader->SetStreamSelection(kAllStreams, FALSE)) ||
        failed("Selecting the video stream", reader->SetStreamSelection(kStream, TRUE))) {
        return {};
    }
    return reader;
}

// Locks and unlocks the frame's memory as the library does before it converts a frame. Nothing is read.
bool touch_frame(IMFSample* sample) {
    ComPtr<IMFMediaBuffer> buffer;
    if (FAILED(sample->ConvertToContiguousBuffer(&buffer)) || !buffer) {
        return false;
    }
    BYTE* data{};
    DWORD maximum{};
    DWORD current{};
    if (FAILED(buffer->Lock(&data, &maximum, &current))) {
        return false;
    }
    return SUCCEEDED(buffer->Unlock());
}

// The negotiated mode of the first round, and whether a later round got another one.
struct ModeRecord {
    std::string first;
    bool changed{};

    void note(const std::string& mode, int round) {
        if (first.empty()) {
            first = mode;
            std::cout << "Negotiated in round " << round << ": " << mode << '\n';
        } else if (mode != first) {
            changed = true;
            std::cout << "Negotiated in round " << round << ": " << mode << " (DIFFERENT)\n";
        }
    }
};

Outcome cycle_open(const std::wstring& link) {
    auto source = open_source(link);
    return source ? finish_source(source, Outcome::ok) : Outcome::failed;
}

Outcome cycle_sync(const std::wstring& link, const Arguments& arguments, ModeRecord& record, int round) {
    auto source = open_source(link);
    if (!source) {
        return Outcome::failed;
    }
    Outcome outcome = Outcome::failed;
    {
        auto reader = make_reader(source.Get(), nullptr);
        const auto mode = reader ? set_mode(reader.Get(), arguments) : std::nullopt;
        if (mode) {
            record.note(*mode, round);
            int frames{};
            bool good = true;
            const auto deadline = Clock::now() + kFrameLimit;
            // A blocked ReadSample is stopped by the watchdog, not here.
            while (good && frames < arguments.frames) {
                DWORD flags{};
                ComPtr<IMFSample> sample;
                const HRESULT result = reader->ReadSample(kStream, 0, nullptr, &flags, nullptr, &sample);
                good = !failed("ReadSample", result) &&
                    (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_ENDOFSTREAM)) == 0 &&
                    (!sample || touch_frame(sample.Get())) && Clock::now() < deadline;
                frames += sample ? 1 : 0;
            }
            if (!good) {
                std::cout << "Frames: " << frames << " of " << arguments.frames << '\n';
            }
            outcome = good ? Outcome::ok : Outcome::failed;
        }
    }
    return finish_source(source, outcome);
}

// Shared by the asynchronous callback and the thread that waits for it. It outlives the callback.
struct AsyncState {
    std::mutex gate;
    std::condition_variable changed;
    bool read_done{};
    bool read_failed{};
    int frames{};
    bool flushed{};
    int running{};  // Callbacks that are running now
    bool final_release{};
};

std::atomic<long> g_callbacks_alive{};

// Only records what happens. Unlike the reader thread, it never touches the reader.
class OwnerCallback final : public IMFSourceReaderCallback {
public:
    explicit OwnerCallback(std::shared_ptr<AsyncState> state) : state_(std::move(state)) { ++g_callbacks_alive; }
    ~OwnerCallback() { --g_callbacks_alive; }
    OwnerCallback(const OwnerCallback&) = delete;
    OwnerCallback& operator=(const OwnerCallback&) = delete;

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
            // Signal only after the object is gone, as the library does.
            const auto state = state_;
            delete this;
            {
                std::lock_guard lock(state->gate);
                state->final_release = true;
            }
            state->changed.notify_all();
        }
        return static_cast<ULONG>(left);
    }
    HRESULT STDMETHODCALLTYPE OnReadSample(HRESULT status, DWORD, DWORD flags, LONGLONG, IMFSample* sample) override {
        {
            std::lock_guard lock(state_->gate);
            ++state_->running;
        }
        const bool good = SUCCEEDED(status) && (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_ENDOFSTREAM)) == 0;
        const bool touched = !good || sample == nullptr || touch_frame(sample);
        {
            std::lock_guard lock(state_->gate);
            --state_->running;
            state_->read_done = true;
            state_->read_failed = state_->read_failed || !good || !touched;
            state_->frames += good && sample != nullptr ? 1 : 0;
        }
        state_->changed.notify_all();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnFlush(DWORD) override {
        {
            std::lock_guard lock(state_->gate);
            state_->flushed = true;
        }
        state_->changed.notify_all();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnEvent(DWORD, IMFMediaEvent*) override { return S_OK; }

private:
    std::atomic<long> references_{1};
    const std::shared_ptr<AsyncState> state_;
};

// As the library's owner thread: this thread issues every read and waits for it, so at most one read is
// outstanding. Stopping: Flush, wait for OnFlush and for running callbacks, release the reader and the
// callback, wait until the callback is gone, then shut the source down. A step that cannot be confirmed
// keeps what may still be in use, and the round reports `kept`.
Outcome cycle_async(const std::wstring& link, const Arguments& arguments, ModeRecord& record, int round) {
    auto source = open_source(link);
    if (!source) {
        return Outcome::failed;
    }
    auto state = std::make_shared<AsyncState>();
    ComPtr<OwnerCallback> callback;
    callback.Attach(new OwnerCallback(state));
    auto reader = make_reader(source.Get(), callback.Get());
    Outcome outcome = Outcome::failed;
    if (reader) {
        const auto mode = set_mode(reader.Get(), arguments);
        if (mode) {
            record.note(*mode, round);
            bool good = true;
            int frames{};
            while (good && frames < arguments.frames) {
                {
                    std::lock_guard lock(state->gate);
                    state->read_done = false;
                }
                if (failed("ReadSample", reader->ReadSample(kStream, 0, nullptr, nullptr, nullptr, nullptr))) {
                    good = false;  // Nothing is outstanding
                    break;
                }
                std::unique_lock lock(state->gate);
                if (!state->changed.wait_for(lock, kFrameLimit, [&state]() { return state->read_done; })) {
                    std::cout << "No frame within " << kFrameLimit.count() << " s.\n";
                    good = false;  // The read is still outstanding; the flush below ends it
                    break;
                }
                good = !state->read_failed;
                frames = state->frames;
            }
            if (!good) {
                std::cout << "Frames: " << frames << " of " << arguments.frames << '\n';
            }
            outcome = good ? Outcome::ok : Outcome::failed;
        }
        const HRESULT flush = reader->Flush(kAllStreams);
        bool confirmed{};
        if (!failed("Flush", flush)) {
            std::unique_lock lock(state->gate);
            confirmed = state->changed.wait_for(
                lock, kStopLimit, [&state]() { return state->flushed && state->running == 0; });
        }
        if (!confirmed) {
            std::cout << "The flush was not confirmed, so the reader, its callback and the camera source are kept.\n";
            keep_forever(reader.Get());
            keep_forever(callback.Get());
            keep_forever(source.Get());
            return Outcome::kept;
        }
    }
    reader.Reset();
    callback.Reset();
    {
        std::unique_lock lock(state->gate);
        if (!state->changed.wait_for(lock, kStopLimit, [&state]() { return state->final_release; })) {
            lock.unlock();
            std::cout << "Media Foundation kept the callback, so the camera source is kept.\n";
            keep_forever(source.Get());
            return Outcome::kept;
        }
    }
    return finish_source(source, outcome);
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
        std::cout << (matches > 1 ? "More than one camera has this name.\n" : "No device fits.\n");
        return false;
    }
    return true;
}

// Returns false if the library did not confirm its cleanup in time; then nothing more is started.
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
            std::cout << "The library did not confirm its cleanup within " << kStopLimit.count() << " s. "
                      << status.error.message << '\n';
            return false;
        }
        std::this_thread::sleep_for(1ms);
    }
}

const char* format_name(std::uint32_t format) {
    switch (format) {
    case WC_CAMERA_FORMAT_RGB32: return "RGB32";
    case WC_CAMERA_FORMAT_YUY2: return "YUY2";
    case WC_CAMERA_FORMAT_NV12: return "NV12";
    case WC_CAMERA_FORMAT_MJPEG: return "MJPG";
    case WC_CAMERA_FORMAT_NONE: return "none";
    default: return "other";
    }
}

std::string library_mode(const wc_format& format) {
    std::ostringstream text;
    if (format.kind == WC_DEVICE_TEST_PATTERN) {
        text << "test pattern ";
    } else {
        text << format_name(format.camera_format) << " (delivered " << format_name(format.delivered_format) << ") ";
    }
    text << format.width << 'x' << format.height << ' ' << format.rate_numerator << '/' << format.rate_denominator
         << " fps, " << (format.progressive_assumed != 0 ? "progressive assumed" : "progressive not assumed");
    return text.str();
}

Outcome library_cycle(Library& library, const Arguments& arguments, ModeRecord& record, int round) {
    wc_error error;
    wc_init_error(&error);
    wc_options options;
    wc_init_options(&options);
    options.assume_progressive = arguments.assume_progressive ? 1U : 0U;
    if (library_failed("Starting", wc_start(library.capture, &library.device.selection, &options, nullptr, &error), error)) {
        return Outcome::failed;
    }
    int frames{};
    bool good = true;
    const auto deadline = Clock::now() + kFrameLimit;
    while (good && frames < arguments.frames) {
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
            good = false;
        }
        std::this_thread::sleep_for(2ms);
    }
    if (good) {
        wc_status status;
        wc_init_status(&status);
        if (wc_get_status(library.capture, &status, &error) == WC_OK && status.has_format != 0) {
            record.note(library_mode(status.format), round);
        } else {
            std::cout << "The library did not report its format.\n";
            good = false;
        }
    }
    if (library_failed("Stopping", wc_stop(library.capture, &error), error)) {
        return Outcome::kept;
    }
    if (!library_wait_until_stopped(library.capture)) {
        return Outcome::kept;
    }
    return good ? Outcome::ok : Outcome::failed;
}

// Returns true only when the capture is freed, and with it the COM the library kept started. The
// measurements after closing mean nothing before that.
bool library_close(Library& library) {
    wc_error error;
    wc_init_error(&error);
    const auto begin = Clock::now();
    const auto deadline = begin + kStopLimit;
    const auto elapsed = [begin]() {
        return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - begin).count();
    };
    while (library.capture != nullptr) {
        const auto result = wc_try_destroy(&library.capture, &error);
        if (result == WC_OK) {
            std::cout << "Session closed after " << elapsed() << " ms\n";
            if (!wait_until_freed(kStopLimit)) {
                std::cout << "The library did not free the capture within " << kStopLimit.count() << " s.\n";
                return false;
            }
            std::cout << "Capture freed after " << elapsed() << " ms\n";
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

std::string megabytes(const std::optional<std::uint64_t>& bytes) {
    if (!bytes) {
        return "?";
    }
    std::ostringstream text;
    text << std::fixed << std::setprecision(2) << static_cast<double>(*bytes) / (1024.0 * 1024.0);
    return text.str();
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

std::string signed_change(const std::optional<std::uint32_t>& from, const std::optional<std::uint32_t>& to) {
    if (!from || !to) {
        return "?";
    }
    const auto change = static_cast<long long>(*to) - static_cast<long long>(*from);
    return (change >= 0 ? "+" : "") + std::to_string(change);
}

void print_settings(const Arguments& arguments, int argc, wchar_t** argv) {
    std::cout << "Command:";
    for (int index = 0; index < argc; ++index) {
        std::cout << " \"" << narrow(argv[index]) << '"';
    }
    std::cout << "\nMode " << mode_name(arguments.mode) << ", " << arguments.cycles << " rounds, "
              << arguments.frames << " frames each, " << arguments.settle_ms << " ms settling, judged from round "
              << arguments.judge_from << '\n';
    if (through_library(arguments.mode)) {
        std::cout << "The library starts COM and Media Foundation itself"
                  << (arguments.persistent_mf ? "; this program also keeps them started for the whole run\n" : "\n");
    } else {
        std::cout << (arguments.persistent_mf ? "COM and Media Foundation started once for the whole run\n"
                                              : "COM and Media Foundation started for each round\n");
    }
    if (arguments.persistent_com) {
        std::cout << "This program also keeps COM started for the whole run, but not Media Foundation\n";
    }
    if (uses_camera(arguments.mode)) {
        std::cout << "Camera \"" << narrow(arguments.camera) << '"';
        if (plain_camera(arguments.mode)) {
            std::cout << ", wanted " << arguments.subtype_name << ' ' << *arguments.width << 'x' << *arguments.height
                      << ' ' << *arguments.fps << " fps";
        } else {
            std::cout << (arguments.assume_progressive ? ", progressive assumed" : "");
        }
        std::cout << '\n';
    }
}

int run(const Arguments& arguments, int argc, wchar_t** argv) {
    print_settings(arguments, argc, argv);
    const auto before = take_handle_census();
    std::cout << "Before: " << count_text(before.handles) << " handles, " << count_text(before.threads)
              << " threads, " << megabytes(before.private_bytes) << " MB private\n";

    // Kept started by this thread for the whole run, if wanted. Rounds still run on their own threads.
    Platform held;
    if ((arguments.persistent_mf || arguments.persistent_com) && !held.start(arguments.persistent_mf)) {
        std::cout << "FAILED\n";
        return 1;
    }

    // Everything that happens once is done before the rounds, so the rounds show only what repeats.
    std::wstring link;
    Library library;
    bool prepared = true;
    if (plain_camera(arguments.mode)) {
        prepared = on_new_thread(true, [&]() {
            const auto found = link_of(arguments.camera);
            link = found.value_or(L"");
            return found ? Outcome::ok : Outcome::failed;
        }) == Outcome::ok;
    } else if (through_library(arguments.mode)) {
        prepared = library_prepare(library, arguments);
    }
    if (!prepared) {
        if (!library_close(library)) {
            std::cout << "CLEANUP NOT CONFIRMED\n";
            held.abandon();
        }
        held.finish();
        std::cout << "FAILED\n";
        return 1;
    }
    const auto after_setup = take_handle_census();
    std::cout << "After setup: " << count_text(after_setup.handles) << " handles, "
              << count_text(after_setup.threads) << " threads\n";

    const bool per_round = !arguments.persistent_mf;
    ModeRecord record;
    std::vector<HandleCensus> rounds;
    Outcome worst = Outcome::ok;
    for (int round = 1; round <= arguments.cycles; ++round) {
        Outcome outcome = Outcome::failed;
        switch (arguments.mode) {
        case Mode::com_mf:
            outcome = on_new_thread(per_round, []() { return Outcome::ok; });
            break;
        case Mode::list:
            outcome = on_new_thread(per_round, []() {
                Activations found;
                return list_cameras(found) ? Outcome::ok : Outcome::failed;
            });
            break;
        case Mode::open:
            outcome = on_new_thread(per_round, [&]() { return cycle_open(link); });
            break;
        case Mode::sync:
            outcome = on_new_thread(per_round, [&]() { return cycle_sync(link, arguments, record, round); });
            break;
        case Mode::async:
            outcome = on_new_thread(per_round, [&]() { return cycle_async(link, arguments, record, round); });
            break;
        case Mode::library_list:
            outcome = library_list(library.capture, true, nullptr) ? Outcome::ok : Outcome::failed;
            break;
        case Mode::pattern:
        case Mode::library:
            outcome = library_cycle(library, arguments, record, round);
            break;
        }
        const auto right_after = take_handle_census();
        std::this_thread::sleep_for(std::chrono::milliseconds(arguments.settle_ms));
        rounds.push_back(take_handle_census());
        const auto& now = rounds.back();
        const auto& previous = rounds.size() > 1 ? rounds[rounds.size() - 2] : after_setup;
        std::cout << "Round " << round
                  << (outcome == Outcome::ok ? "" : outcome == Outcome::failed ? " FAILED" : " CLEANUP NOT CONFIRMED")
                  << ": " << count_text(right_after.handles) << " handles at once, " << count_text(now.handles)
                  << " after settling (" << signed_change(previous.handles, now.handles) << "), "
                  << count_text(now.threads) << " threads, " << megabytes(now.private_bytes) << " MB private";
        if (arguments.mode == Mode::async) {
            std::cout << ", callbacks alive " << g_callbacks_alive.load();
        }
        std::cout << "\n  changed: " << describe_type_changes(previous, now) << '\n';
        if (outcome != Outcome::ok) {
            worst = outcome == Outcome::kept || worst == Outcome::kept ? Outcome::kept : Outcome::failed;
            std::cout << "No more rounds, so nothing is started again after a problem.\n";
            break;
        }
    }

    // Something may still use COM and Media Foundation after an unconfirmed cleanup, so they stay started.
    const bool closed = library.capture == nullptr || library_close(library);
    bool platform_closed = true;
    if (worst == Outcome::kept || !closed) {
        held.abandon();
    } else {
        platform_closed = held.finish();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(arguments.settle_ms));
    const auto at_end = take_handle_census();

    const int completed = static_cast<int>(rounds.size());
    const int from = std::min(arguments.judge_from, completed);
    const auto& judged = rounds[static_cast<std::size_t>(from - 1)];
    const auto& last = rounds.back();
    std::optional<long long> growth;
    if (judged.handles && last.handles) {
        growth = static_cast<long long>(*last.handles) - static_cast<long long>(*judged.handles);
    }
    std::cout << "\nRounds completed: " << completed << " of " << arguments.cycles << '\n';
    std::cout << "Round " << from << " to " << completed << ": " << signed_change(judged.handles, last.handles)
              << " handles";
    if (growth && completed > from) {
        std::cout << ", " << std::fixed << std::setprecision(2)
                  << static_cast<double>(*growth) / (completed - from) << " per round";
    }
    std::cout << ", private memory " << megabytes(judged.private_bytes) << " -> " << megabytes(last.private_bytes)
              << " MB\n";
    if (arguments.mode == Mode::async) {
        std::cout << "Callbacks alive at the end: " << g_callbacks_alive.load() << '\n';
    }
    if (record.changed) {
        std::cout << "The negotiated mode changed between rounds.\n";
    }
    const bool confirmed = closed && worst != Outcome::kept;
    if (!confirmed) {
        std::cout << "CLEANUP NOT CONFIRMED. The last numbers were taken while something may still be open.\n";
    }
    std::cout << (confirmed ? "After closing everything: " : "At the end: ") << count_text(at_end.handles) << " handles, "
              << count_text(at_end.threads) << " threads\n";

    const std::string judged_title = "Round " + std::to_string(from);
    const char* titles[]{"Before", "Setup", "Round 1", judged_title.c_str(), "Last round", confirmed ? "Closed" : "At end"};
    const HandleCensus columns[]{before, after_setup, rounds.front(), judged, last, at_end};
    std::cout << "\nChange = last round minus round " << from << '\n';
    print_handle_types(titles, columns, 5, 3);
    std::cout << (confirmed ? "\nChange = after closing minus before\n" : "\nChange = at the end minus before\n");
    print_handle_types(titles, columns, 6, 0);

    bool certain = true;
    // The final census belongs here too: conclusions about cleanup rest on it.
    for (const auto* census : {&before, &after_setup, &judged, &last, &at_end}) {
        if (!census->types_certain) {
            certain = false;
            std::cout << "Uncertain measurement: " << census->problem << '\n';
        }
    }
    const bool within = !arguments.max_growth || (growth && *growth <= *arguments.max_growth);
    if (!within) {
        std::cout << "Handles grew by more than " << *arguments.max_growth << ".\n";
    }
    if (!platform_closed) {
        std::cout << "Shutting down Media Foundation failed.\n";
    }
    const bool good = worst == Outcome::ok && completed == arguments.cycles && closed && platform_closed &&
        within && !record.changed;
    if (!good) {
        std::cout << "FAILED\n";
        return 1;
    }
    if (!certain) {
        std::cout << "UNCERTAIN\n";
        return 3;
    }
    std::cout << "OK\n";
    return 0;
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    const auto arguments = read_arguments(argc, argv);
    if (!arguments) {
        return usage();
    }
    try {
        return run(*arguments, argc, argv);
    } catch (const std::exception& problem) {
        std::cout << "Stopped: " << problem.what() << "\nFAILED\n";
        return 1;
    }
}
