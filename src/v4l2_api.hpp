#pragma once

// The system calls of the Linux backend, so that tests can replace them.

#include "webcam_interface/capture_service.hpp"

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace webcam_interface::native {

enum class WaitResult { ready, woken, failed };

// Every call returns -errno on failure.
class V4l2Api {
public:
    virtual ~V4l2Api() = default;

    // Stable paths of the video devices, without opening them. The names under /dev/v4l/by-id and
    // by-path are preferred, because /dev/video0 may be another camera after a restart.
    [[nodiscard]] virtual std::vector<std::string> device_paths() = 0;
    [[nodiscard]] virtual int open_device(const std::string& path) noexcept = 0;
    virtual void close_device(int file) noexcept = 0;
    [[nodiscard]] virtual int control(int file, unsigned long request, void* argument) noexcept = 0;
    // Returns nullptr on failure.
    [[nodiscard]] virtual void* map(int file, std::size_t length, std::int64_t offset) noexcept = 0;
    virtual int unmap(void* memory, std::size_t length) noexcept = 0;

    // A wake object ends a wait_for_frame from another thread.
    [[nodiscard]] virtual int create_wake() noexcept = 0;
    virtual void wake(int wake_file) noexcept = 0;
    [[nodiscard]] virtual WaitResult wait_for_frame(int file, int wake_file) noexcept = 0;
};

[[nodiscard]] std::shared_ptr<V4l2Api> make_system_v4l2_api();
[[nodiscard]] std::shared_ptr<BackendPlatform> make_v4l2_platform(std::shared_ptr<V4l2Api> api);

} // namespace webcam_interface::native
