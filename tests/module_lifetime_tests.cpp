// Loads the shared library by hand, as a plug-in host would. It is not linked with it.
// Usage: webcam_module_tests <library>

#include "webcam_interface/capture_api.h"

#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace {

using namespace std::chrono_literals;

#define REQUIRE(condition) \
    do { if (!(condition)) { std::printf("line %d: %s\n", __LINE__, #condition); return false; } } while (0)

#ifdef _WIN32
using Library = HMODULE;
Library load(const char* path) { return LoadLibraryA(path); }
void unload(Library library) { FreeLibrary(library); }
bool loaded(const char* path) { return GetModuleHandleA(path) != nullptr; }
void* find(Library library, const char* name) { return reinterpret_cast<void*>(GetProcAddress(library, name)); }
#else
using Library = void*;
bool g_refuse_pin{};
bool g_refused{};
Library load(const char* path) { return dlopen(path, RTLD_NOW | RTLD_LOCAL); }
void unload(Library library) { dlclose(library); }
bool loaded(const char* path) {
    void* const library = dlopen(path, RTLD_NOW | RTLD_NOLOAD);
    if (library != nullptr) {
        dlclose(library);
    }
    return library != nullptr;
}
void* find(Library library, const char* name) { return dlsym(library, name); }
#endif

struct Api {
    explicit Api(Library library)
        : version(reinterpret_cast<decltype(version)>(find(library, "wc_abi_version"))),
          create(reinterpret_cast<decltype(create)>(find(library, "wc_create"))),
          enumerate(reinterpret_cast<decltype(enumerate)>(find(library, "wc_enumerate"))),
          catalog(reinterpret_cast<decltype(catalog)>(find(library, "wc_get_catalog"))),
          device(reinterpret_cast<decltype(device)>(find(library, "wc_get_device"))),
          start(reinterpret_cast<decltype(start)>(find(library, "wc_start"))),
          take(reinterpret_cast<decltype(take)>(find(library, "wc_take_latest"))),
          release(reinterpret_cast<decltype(release)>(find(library, "wc_frame_release"))),
          retire(reinterpret_cast<decltype(retire)>(find(library, "wc_retire"))) {}

    decltype(&wc_abi_version) version;
    decltype(&wc_create) create;
    decltype(&wc_enumerate) enumerate;
    decltype(&wc_get_catalog) catalog;
    decltype(&wc_get_device) device;
    decltype(&wc_start) start;
    decltype(&wc_take_latest) take;
    decltype(&wc_frame_release) release;
    decltype(&wc_retire) retire;
};

// Starts the test pattern and waits for a picture.
bool run_pattern(const Api& api, wc_capture* capture) {
    wc_error error;
    wc_init_error(&error);
    REQUIRE(api.enumerate(capture, WC_ENUMERATE_PATTERN_ONLY, nullptr, &error) == WC_OK);
    wc_catalog catalog;
    wc_init_catalog(&catalog);
    do {
        std::this_thread::sleep_for(5ms);
        REQUIRE(api.catalog(capture, &catalog, &error) == WC_OK);
    } while (catalog.state == WC_CATALOG_IN_PROGRESS);
    wc_device device;
    wc_init_device(&device);
    REQUIRE(api.device(capture, catalog.catalog_id, 0, &device, &error) == WC_OK);
    REQUIRE(device.kind == WC_DEVICE_TEST_PATTERN);
    REQUIRE(api.start(capture, &device.selection, nullptr, nullptr, &error) == WC_OK);
    wc_frame* frame{};
    for (int i = 0; i < 2000 && frame == nullptr; ++i) {
        std::this_thread::sleep_for(5ms);
        REQUIRE(api.take(capture, &frame, &error) >= 0);
    }
    REQUIRE(frame != nullptr);
    api.release(frame);
    return true;
}

bool run(const char* path) {
    // Without a capture nothing has started, so the library may come and go.
    for (int i = 0; i < 3; ++i) {
        const auto library = load(path);
        REQUIRE(library != nullptr);
        REQUIRE(Api{library}.version() == WC_ABI_VERSION);
        unload(library);
        REQUIRE(!loaded(path));
    }

    auto library = load(path);
    REQUIRE(library != nullptr);
    Api api{library};
    wc_create_info info;
    wc_init_create_info(&info);
    wc_capture* capture{};
    wc_error error;
    wc_init_error(&error);

#ifndef _WIN32
    // If the library cannot be kept loaded, nothing may start: its threads would lose their code.
    g_refuse_pin = true;
    REQUIRE(api.create(&info, &capture, &error) == WC_ERROR_INTERNAL);
    REQUIRE(g_refused && capture == nullptr && error.native_code < 0 && error.message[0] != '\0');
    std::printf("Refused as it should be: %s (%d)\n", error.message, error.native_code);
    g_refuse_pin = false;
    unload(library);
    REQUIRE(!loaded(path));
    library = load(path);
    REQUIRE(library != nullptr);
    api = Api{library};
#endif

    REQUIRE(api.create(&info, &capture, &error) == WC_OK);
    REQUIRE(run_pattern(api, capture));
    // The host gives the library up while the pattern still runs. Its threads must not lose their code.
    for (int i = 0; i < 5; ++i) {
        unload(library);
    }
    REQUIRE(loaded(path));
    api.retire(&capture);
    REQUIRE(capture == nullptr);
    std::this_thread::sleep_for(300ms);
    REQUIRE(loaded(path));
    return true;
}

} // namespace

#ifndef _WIN32
// The library finds this one first, because this program exports it. So the test can make its pin fail.
extern "C" __attribute__((visibility("default"))) void* dlopen(const char* path, int flags) noexcept {
    static const auto real = reinterpret_cast<void* (*)(const char*, int)>(dlsym(RTLD_NEXT, "dlopen"));
    if (g_refuse_pin && (flags & RTLD_NODELETE) != 0) {
        g_refused = true;
        return nullptr;
    }
    return real(path, flags);
}
#endif

int main(int argc, char** argv) {
    if (argc != 2 || !run(argv[1])) {
        return 1;
    }
    std::puts("OK");
    return 0;
}
