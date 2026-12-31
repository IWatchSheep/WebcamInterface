#include "device_watch.hpp"

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cfgmgr32.h>

#include <array>
#include <mutex>

namespace {

// Written out here, because the headers only declare them for programs that define all of their GUIDs.
constexpr GUID kVideoCamera{0xe5323777, 0xf976, 0x4f5b, {0x9b, 0x55, 0xb9, 0x46, 0x99, 0xc4, 0x6e, 0x44}}; // KSCATEGORY_VIDEO_CAMERA
constexpr GUID kVideo{0x6994ad05, 0x93ef, 0x11d0, {0xa3, 0xcc, 0x00, 0xa0, 0xc9, 0x22, 0x31, 0x96}};       // KSCATEGORY_VIDEO
constexpr GUID kUsbDevice{0xa5dcbf10, 0x6530, 0x11d2, {0x90, 0x1f, 0x00, 0xc0, 0x4f, 0xb9, 0x51, 0xed}};   // GUID_DEVINTERFACE_USB_DEVICE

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
            DeviceEvent event{arrived, !IsEqualGUID(device.ClassGuid, kUsbDevice), {}, now};
            // Device paths are ASCII. Windows does not promise the same capitals each time.
            for (const wchar_t* letter = device.SymbolicLink; *letter != L'\0'; ++letter) {
                const wchar_t c = *letter;
                event.link.push_back(c >= L'A' && c <= L'Z' ? static_cast<char>(c - L'A' + L'a')
                                                          : c < 128 ? static_cast<char>(c) : '?');
            }
            events_.push_back(std::move(event));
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
