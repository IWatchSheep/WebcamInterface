// Keeps the shared library and its process-wide runtime alive until the process ends.

#include "process_runtime.hpp"

#include <dlfcn.h>

#include <cerrno>
#include <cstddef>
#include <new>

namespace webcam_interface {
namespace {

// Opening the library once more with RTLD_NODELETE keeps it loaded, even after dlclose.
[[nodiscard]] std::int32_t pin_module() noexcept {
    static int anchor{};
    Dl_info info{};
    if (::dladdr(&anchor, &info) == 0 || info.dli_fname == nullptr) {
        return -ENOENT;
    }
    // A program that contains the library itself needs no pin, and cannot be opened this way.
    void* const module = ::dlopen(info.dli_fname, RTLD_NOW | RTLD_NOLOAD | RTLD_NODELETE);
    if (module != nullptr) {
        ::dlclose(module);
    }
    return 0;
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
