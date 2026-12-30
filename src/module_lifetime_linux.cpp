// Keeps the shared library and its process-wide runtime alive until the process ends.

#include "process_runtime.hpp"

#include <dlfcn.h>
#include <link.h>

#include <cerrno>
#include <cstddef>
#include <new>

namespace webcam_interface {
namespace {

// Opening the library once more with RTLD_NODELETE keeps it loaded, even after dlclose.
[[nodiscard]] std::int32_t pin_module() noexcept {
    static int anchor{};
    Dl_info info{};
    link_map* own{};
    if (::dladdr1(&anchor, &info, reinterpret_cast<void**>(&own), RTLD_DL_LINKMAP) == 0 || own == nullptr) {
        return -ENOENT;
    }
    // The main program has no name here. It cannot be unloaded, so it needs no pin.
    if (own->l_name == nullptr || own->l_name[0] == '\0') {
        return 0;
    }
    void* const module = ::dlopen(own->l_name, RTLD_NOW | RTLD_NOLOAD | RTLD_NODELETE);
    if (module == nullptr) {
        return -ELIBACC;
    }
    // The name must have led to this library and not to another one.
    link_map* pinned{};
    const bool same = ::dlinfo(module, RTLD_DI_LINKMAP, &pinned) == 0 && pinned == own;
    ::dlclose(module);
    return same ? 0 : -ELIBACC;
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
