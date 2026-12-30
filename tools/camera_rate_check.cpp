// Finds out why a camera delivers fewer pictures than it offers. Windows only.
//
// It does not use this project's library, so both can be compared: a plain Media Foundation reader takes
// the pictures and drops them unseen. It prints numbers only, and changes no setting of the camera.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <dshow.h>
#include <ks.h>
#include <ksmedia.h>
#include <ksproxy.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;
using Microsoft::WRL::ComPtr;

constexpr auto kStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);

int usage() {
    std::cout << "camera_rate_check --camera \"NAME\" [--seconds NUMBER]\n"
                 "Turns on the camera with exactly this name for 5 seconds, or up to 60, and measures its rate.\n"
                 "Without a name, no camera is used. Pictures are not shown, saved or sent.\n";
    return EXIT_FAILURE;
}

bool failed(const char* step, HRESULT code) {
    if (SUCCEEDED(code)) {
        return false;
    }
    std::cout << step << " failed: 0x" << std::hex << static_cast<unsigned long>(code) << std::dec << '\n';
    return true;
}

ComPtr<IMFMediaSource> open(const std::wstring& name) {
    ComPtr<IMFAttributes> wanted;
    if (failed("Preparing", MFCreateAttributes(&wanted, 1)) ||
        failed("Preparing", wanted->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID))) {
        return {};
    }
    IMFActivate** list{};
    UINT32 count{};
    if (failed("Listing cameras", MFEnumDeviceSources(wanted.Get(), &list, &count))) {
        return {};
    }
    std::vector<ComPtr<IMFActivate>> matches;
    for (UINT32 i = 0; i < count; ++i) {
        WCHAR* text{};
        UINT32 length{};
        if (SUCCEEDED(list[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &text, &length))) {
            if (name == std::wstring_view{text, length}) {
                matches.emplace_back(list[i]);
            }
            CoTaskMemFree(text);
        }
        list[i]->Release();
    }
    CoTaskMemFree(list);
    if (matches.size() != 1) {
        std::cout << (matches.empty() ? "There is no camera with this name.\n" : "Several cameras have this name.\n");
        return {};
    }
    ComPtr<IMFMediaSource> source;
    if (failed("Opening the camera", matches.front()->ActivateObject(IID_PPV_ARGS(&source)))) {
        return {};
    }
    return source;
}

// The camera's own exposure. A picture cannot be exposed for longer than the time between two pictures, so
// a long exposure forces a low rate.
void print_exposure(IMFMediaSource* source, const char* when) {
    ComPtr<IAMCameraControl> control;
    long value{};
    long flags{};
    if (SUCCEEDED(source->QueryInterface(IID_PPV_ARGS(&control))) &&
        SUCCEEDED(control->Get(CameraControl_Exposure, &value, &flags))) {
        const double seconds = std::pow(2.0, value);
        std::cout << "Exposure " << when << ": 2^" << value << " s = " << seconds * 1000 << " ms, "
                  << ((flags & CameraControl_Flags_Auto) != 0 ? "automatic" : "manual") << ", allows at most "
                  << 1 / seconds << " fps\n";
    } else {
        std::cout << "Exposure " << when << ": the camera does not say\n";
    }
}

void print_priority(IMFMediaSource* source) {
    ComPtr<IKsControl> control;
    KSPROPERTY_CAMERACONTROL_S property{};
    property.Property.Set = PROPSETID_VIDCAP_CAMERACONTROL;
    property.Property.Id = KSPROPERTY_CAMERACONTROL_AUTO_EXPOSURE_PRIORITY;
    property.Property.Flags = KSPROPERTY_TYPE_GET;
    ULONG size{};
    if (SUCCEEDED(source->QueryInterface(IID_PPV_ARGS(&control))) &&
        SUCCEEDED(control->KsProperty(&property.Property, sizeof(property), &property, sizeof(property), &size))) {
        std::cout << "Low light setting: the camera " << (property.Value != 0 ? "MAY" : "may not")
                  << " lower its rate for a longer exposure\n";
    } else {
        std::cout << "Low light setting: the camera does not say\n";
    }
}

struct Mode {
    UINT32 width{};
    UINT32 height{};
    UINT32 numerator{};
    UINT32 denominator{};
    GUID format{};
};

Mode read(IMFMediaType* type) {
    Mode mode;
    MFGetAttributeSize(type, MF_MT_FRAME_SIZE, &mode.width, &mode.height);
    MFGetAttributeRatio(type, MF_MT_FRAME_RATE, &mode.numerator, &mode.denominator);
    type->GetGUID(MF_MT_SUBTYPE, &mode.format);
    return mode;
}

void print(const Mode& mode) {
    const auto code = mode.format.Data1;
    std::cout << mode.width << 'x' << mode.height << ' ';
    for (int shift = 0; shift < 32; shift += 8) {
        const auto letter = static_cast<char>(code >> shift & 0xFFU);
        std::cout << (letter >= ' ' && letter <= '~' ? letter : '?');
    }
    std::cout << ' ' << (mode.denominator != 0 ? static_cast<double>(mode.numerator) / mode.denominator : 0) << " fps";
}

// Reads for some seconds. Compares the camera's own clock with the arrival here.
bool measure(IMFSourceReader* reader, int seconds) {
    std::vector<double> stamps;
    std::vector<double> arrivals;
    int ticks{};
    int marked{};
    const auto begin = Clock::now();
    const auto now = [begin]() { return std::chrono::duration<double, std::milli>(Clock::now() - begin).count(); };
    while (now() < seconds * 1000.0) {
        DWORD flags{};
        LONGLONG stamp{};
        ComPtr<IMFSample> sample;
        if (failed("Reading", reader->ReadSample(kStream, 0, nullptr, &flags, &stamp, &sample))) {
            return false;
        }
        if ((flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_ENDOFSTREAM)) != 0) {
            std::cout << "The camera stopped.\n";
            return false;
        }
        ticks += (flags & MF_SOURCE_READERF_STREAMTICK) != 0 ? 1 : 0;
        if (sample) {
            UINT32 gap{};
            marked += SUCCEEDED(sample->GetUINT32(MFSampleExtension_Discontinuity, &gap)) && gap != 0 ? 1 : 0;
            stamps.push_back(static_cast<double>(stamp) / 10'000);
            arrivals.push_back(now());
        }
    }
    if (stamps.size() < 10) {
        std::cout << "Only " << stamps.size() << " pictures arrived.\n";
        return false;
    }
    const auto report = [](const char* what, const std::vector<double>& times) {
        std::vector<double> steps;
        for (std::size_t i = 1; i < times.size(); ++i) {
            steps.push_back(times[i] - times[i - 1]);
        }
        std::sort(steps.begin(), steps.end());
        std::cout << what << ": " << static_cast<double>(steps.size()) * 1000 / (times.back() - times.front())
                  << " fps. Between pictures: shortest " << steps.front() << ", middle " << steps[steps.size() / 2]
                  << ", longest " << steps.back() << " ms\n";
    };
    std::cout << "Pictures: " << stamps.size() << ". First after " << arrivals.front() << " ms. Reported as missing: "
              << ticks << ". Marked as following a gap: " << marked << '\n';
    report("By the camera's time stamps", stamps);
    report("By their arrival here", arrivals);
    return true;
}

bool run(const std::wstring& name, int seconds) {
    const auto source = open(name);
    if (!source) {
        return false;
    }
    struct Shutdown {
        IMFMediaSource* source;
        ~Shutdown() { source->Shutdown(); }
    } shutdown{source.Get()};

    ComPtr<IMFSourceReader> reader;
    ComPtr<IMFAttributes> attributes;
    if (failed("Preparing", MFCreateAttributes(&attributes, 2)) ||
        failed("Preparing", attributes->SetUINT32(MF_READWRITE_DISABLE_CONVERTERS, TRUE)) ||
        failed("Preparing", attributes->SetUINT32(MF_SOURCE_READER_DISCONNECT_MEDIASOURCE_ON_SHUTDOWN, TRUE)) ||
        failed("Opening the reader", MFCreateSourceReaderFromMediaSource(source.Get(), attributes.Get(), &reader))) {
        return false;
    }
    // The same choice as the library: 640x480 with 30 fps, YUY2 first. Then every other way to get it.
    std::vector<ComPtr<IMFMediaType>> chosen;
    std::cout << "Offered at 640x480:\n";
    for (DWORD i = 0; i < 1000; ++i) {
        ComPtr<IMFMediaType> type;
        if (FAILED(reader->GetNativeMediaType(kStream, i, &type))) {
            break;
        }
        const auto mode = read(type.Get());
        if (mode.width == 640 && mode.height == 480) {
            std::cout << "  ";
            print(mode);
            std::cout << '\n';
            const auto same = [&mode](const ComPtr<IMFMediaType>& other) { return read(other.Get()).format == mode.format; };
            if (mode.denominator != 0 && std::lround(static_cast<double>(mode.numerator) / mode.denominator) == 30 &&
                std::none_of(chosen.begin(), chosen.end(), same)) {
                chosen.push_back(type);
            }
        }
    }
    if (chosen.empty()) {
        std::cout << "There is no mode with 640x480 and 30 fps.\n";
        return false;
    }
    std::stable_partition(chosen.begin(), chosen.end(),
        [](const ComPtr<IMFMediaType>& type) { return read(type.Get()).format == MFVideoFormat_YUY2; });
    print_priority(source.Get());
    bool good = true;
    for (const auto& type : chosen) {
        std::cout << "\nMeasuring ";
        print(read(type.Get()));
        std::cout << '\n';
        if (failed("Choosing the mode", reader->SetCurrentMediaType(kStream, nullptr, type.Get()))) {
            good = false;
            continue;
        }
        good = measure(reader.Get(), seconds) && good;
        print_exposure(source.Get(), "at the end");
    }
    return good;
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    std::wstring name;
    int seconds = 5;
    for (int i = 1; i < argc; i += 2) {
        const std::wstring_view option = argv[i];
        if (i + 1 >= argc) {
            return usage();
        }
        if (option == L"--camera") {
            name = argv[i + 1];
        } else if (option == L"--seconds") {
            seconds = _wtoi(argv[i + 1]);
        } else {
            return usage();
        }
    }
    if (name.empty() || seconds < 1 || seconds > 60) {
        return usage();
    }
    if (failed("Starting COM", CoInitializeEx(nullptr, COINIT_MULTITHREADED))) {
        return EXIT_FAILURE;
    }
    bool good{};
    if (!failed("Starting Media Foundation", MFStartup(MF_VERSION))) {
        good = run(name, seconds);
        MFShutdown();
    }
    CoUninitialize();
    std::cout << (good ? "OK\n" : "FAILED\n");
    return good ? EXIT_SUCCESS : EXIT_FAILURE;
}
