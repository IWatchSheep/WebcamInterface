// Keeps the DLL and its process-wide runtime alive until the process ends. There is no DllMain.

#include "process_runtime.hpp"

#include <cstddef>
#include <new>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace webcam_interface {
namespace {

// Pinning again after a success changes nothing.
[[nodiscard]] std::int32_t pin_module() noexcept {
    static int anchor{};
    HMODULE module{};
    return GetModuleHandleExW(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&anchor), &module)
        ? S_OK
        : HRESULT_FROM_WIN32(GetLastError());
}

[[nodiscard]] std::unique_ptr<ICaptureSource> make_source(SourceKind kind) {
    return kind == SourceKind::camera ? make_camera_source() : make_test_pattern_source();
}

} // namespace

CaptureRuntime& process_runtime() {
    // Never destroyed: the cleanup thread and stuck captures may still use it at exit.
    alignas(CaptureRuntime) static std::byte storage[sizeof(CaptureRuntime)];
    static auto* const runtime = ::new (static_cast<void*>(storage)) CaptureRuntime(RuntimeConfig{
        make_source,
        pin_module,
        [](std::function<void()> work) { std::thread(std::move(work)).detach(); }});
    return *runtime;
}

} // namespace webcam_interface
