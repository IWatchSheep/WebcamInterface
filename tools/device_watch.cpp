#include "device_watch.hpp"

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <initguid.h> // Defines the property keys of the next headers

#include <cfgmgr32.h>
#include <devpkey.h>

#include "webcam_interface/device_identity.hpp"

#include <algorithm>
#include <array>
#include <mutex>
#include <string_view>

namespace {

// Written out here, because the headers only declare them for programs that define all of their GUIDs.
constexpr GUID kVideoCamera{0xe5323777, 0xf976, 0x4f5b, {0x9b, 0x55, 0xb9, 0x46, 0x99, 0xc4, 0x6e, 0x44}}; // KSCATEGORY_VIDEO_CAMERA
constexpr GUID kVideo{0x6994ad05, 0x93ef, 0x11d0, {0xa3, 0xcc, 0x00, 0xa0, 0xc9, 0x22, 0x31, 0x96}};       // KSCATEGORY_VIDEO
constexpr GUID kUsbDevice{0xa5dcbf10, 0x6530, 0x11d2, {0x90, 0x1f, 0x00, 0xc0, 0x4f, 0xb9, 0x51, 0xed}};   // GUID_DEVINTERFACE_USB_DEVICE

// Windows does not promise the same capitals each time, so ASCII letters are made equal, as the library does.
std::wstring same_case(std::wstring_view text) {
    std::wstring result{text};
    for (auto& letter : result) {
        if (letter >= L'A' && letter <= L'Z') {
            letter = static_cast<wchar_t>(letter - L'A' + L'a');
        }
    }
    return result;
}

// The connected devices of a kind, or only those of one device. Null if Windows does not say.
std::optional<std::vector<std::wstring>> connected(const GUID& kind, const std::wstring& instance = {}) {
    GUID copy = kind;
    std::wstring name = instance;
    wchar_t* const only = name.empty() ? nullptr : name.data();
    for (int attempt = 0; attempt < 5; ++attempt) { // The list may grow between the two calls
        ULONG size{};
        if (CM_Get_Device_Interface_List_SizeW(&size, &copy, only, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS) {
            return std::nullopt;
        }
        std::vector<wchar_t> text(std::max<ULONG>(size, 1U));
        const auto result = CM_Get_Device_Interface_ListW(&copy, only, text.data(), static_cast<ULONG>(text.size()),
            CM_GET_DEVICE_INTERFACE_LIST_PRESENT);
        if (result == CR_BUFFER_SMALL) {
            continue;
        }
        if (result != CR_SUCCESS) {
            return std::nullopt;
        }
        std::vector<std::wstring> links;
        for (const wchar_t* link = text.data(); *link != L'\0'; link += links.back().size() + 1U) {
            links.emplace_back(link);
        }
        return links;
    }
    return std::nullopt;
}

// The device an interface belongs to, or nothing.
std::wstring instance_of(const std::wstring& link) {
    std::array<wchar_t, MAX_DEVICE_ID_LEN + 1> text{};
    ULONG size = sizeof(text) - sizeof(wchar_t);
    DEVPROPTYPE type{};
    const auto result = CM_Get_Device_Interface_PropertyW(link.c_str(), &DEVPKEY_Device_InstanceId, &type,
        reinterpret_cast<BYTE*>(text.data()), &size, 0);
    return result == CR_SUCCESS && type == DEVPROP_TYPE_STRING ? text.data() : std::wstring{};
}

std::wstring parent_of(std::wstring instance) {
    DEVINST device{};
    DEVINST parent{};
    std::array<wchar_t, MAX_DEVICE_ID_LEN + 1> text{};
    if (CM_Locate_DevNodeW(&device, instance.data(), CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS ||
        CM_Get_Parent(&parent, device, 0) != CR_SUCCESS ||
        CM_Get_Device_IDW(parent, text.data(), static_cast<ULONG>(text.size()), 0) != CR_SUCCESS) {
        return {};
    }
    return text.data();
}

class WindowsWatch final : public DeviceWatch {
public:
    WindowsWatch() = default;
    WindowsWatch(const WindowsWatch&) = delete;
    WindowsWatch& operator=(const WindowsWatch&) = delete;
    ~WindowsWatch() override {
        for (const auto handle : handles_) {
            if (handle != nullptr) {
                CM_Unregister_Notification(handle); // Waits for calls that are still running
            }
        }
    }

    [[nodiscard]] bool begin() {
        const std::array classes{kVideoCamera, kVideo, kUsbDevice};
        for (std::size_t i = 0; i < classes.size(); ++i) {
            CM_NOTIFY_FILTER filter{};
            filter.cbSize = sizeof(filter);
            filter.FilterType = CM_NOTIFY_FILTER_TYPE_DEVICEINTERFACE;
            filter.u.DeviceInterface.ClassGuid = classes[i];
            if (CM_Register_Notification(&filter, this, &WindowsWatch::notify, &handles_[i]) != CR_SUCCESS) {
                handles_[i] = nullptr;
                return false;
            }
        }
        return true;
    }

    [[nodiscard]] std::vector<DeviceEvent> events() const override {
        const std::lock_guard lock(mutex_);
        return incomplete_ ? std::vector<DeviceEvent>{} : events_;
    }

    [[nodiscard]] std::optional<CameraLinks> identify(std::span<const std::uint8_t> identity) const override {
        std::vector<std::wstring> all;
        for (const auto& kind : {kVideoCamera, kVideo}) {
            const auto links = connected(kind);
            if (!links) {
                return std::nullopt;
            }
            all.insert(all.end(), links->begin(), links->end());
        }
        // The library makes the identity from exactly this text, so equal means the same camera.
        std::wstring instance;
        for (const auto& link : all) {
            const auto text = same_case(link);
            const auto found = webcam_interface::make_device_identity(std::as_bytes(std::span{text}));
            if (!std::equal(found.begin(), found.end(), identity.begin(), identity.end())) {
                continue;
            }
            const auto owner = same_case(instance_of(link));
            if (owner.empty() || (!instance.empty() && owner != instance)) {
                return std::nullopt;
            }
            instance = owner;
        }
        if (instance.empty()) {
            return std::nullopt;
        }
        CameraLinks result;
        for (const auto& link : all) {
            const auto owner = same_case(instance_of(link));
            if (owner.empty()) {
                return std::nullopt; // It might be another name of this camera
            }
            if (owner == instance) {
                result.camera.push_back(same_case(link));
            }
        }
        if (instance.starts_with(L"usb\\")) {
            // One part of a larger USB device, such as a camera with a microphone, has "&mi_" in its name.
            const auto device = instance.find(L"&mi_") == std::wstring::npos ? instance : parent_of(instance);
            const auto usb = device.empty() ? std::nullopt : connected(kUsbDevice, device);
            if (!usb || usb->size() != 1) {
                return std::nullopt;
            }
            result.usb = same_case(usb->front());
        }
        return result;
    }

private:
    static DWORD CALLBACK notify(HCMNOTIFICATION, void* context, CM_NOTIFY_ACTION action, PCM_NOTIFY_EVENT_DATA data, DWORD) {
        const auto now = std::chrono::steady_clock::now();
        const bool arrived = action == CM_NOTIFY_ACTION_DEVICEINTERFACEARRIVAL;
        if (arrived || action == CM_NOTIFY_ACTION_DEVICEINTERFACEREMOVAL) {
            static_cast<WindowsWatch*>(context)->add(arrived, data->u.DeviceInterface, now);
        }
        return ERROR_SUCCESS;
    }

    template <typename Interface>
    void add(bool arrived, const Interface& device, std::chrono::steady_clock::time_point now) noexcept {
        const std::lock_guard lock(mutex_);
        try {
            events_.push_back({arrived, same_case(device.SymbolicLink), now});
        } catch (...) {
            incomplete_ = true; // A gap could make a time look too good
        }
    }

    mutable std::mutex mutex_;
    std::vector<DeviceEvent> events_;
    bool incomplete_{};
    std::array<HCMNOTIFICATION, 3> handles_{};
};

} // namespace

bool can_watch_devices() { return true; }

std::unique_ptr<DeviceWatch> watch_devices() {
    auto watch = std::make_unique<WindowsWatch>();
    return watch->begin() ? std::move(watch) : nullptr;
}

#else

bool can_watch_devices() { return false; }

std::unique_ptr<DeviceWatch> watch_devices() { return nullptr; }

#endif
