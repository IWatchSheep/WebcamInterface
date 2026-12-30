/* A real C program using webcam_interface.dll. It runs only the test pattern.
 * It ends while one capture is still running and another was just given up. Both must be safe. */

#include "capture_api_layout.h"

#include <stdio.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#define LIBRARY_HANDLE HMODULE
#define FIND_LIBRARY() GetModuleHandleW(L"webcam_interface.dll")
#define FREE_LIBRARY(library) FreeLibrary(library)
#define WAIT_MS(time) Sleep(time)
#else
#include <dlfcn.h>
#include <unistd.h>
#define LIBRARY_HANDLE void*
#define FIND_LIBRARY() dlopen("libwebcam_interface.so.1", RTLD_NOW | RTLD_NOLOAD)
#define FREE_LIBRARY(library) dlclose(library)
#define WAIT_MS(time) usleep((time) * 1000)
#endif

#define REQUIRE(condition) \
    do { if (!(condition)) { printf("line %d: %s: %s\n", __LINE__, #condition, error.message); return 1; } } while (0)

static wc_error error;

static int run(wc_capture** capture) {
    wc_create_info info;
    wc_catalog catalog;
    wc_device device;
    wc_frame_info frame_info;
    wc_frame* frame = NULL;
    const uint8_t* pixels = NULL;
    int tries;

    wc_init_create_info(&info);
    wc_init_catalog(&catalog);
    wc_init_device(&device);
    wc_init_frame_info(&frame_info);
    REQUIRE(wc_create(&info, capture, &error) == WC_OK);
    REQUIRE(wc_enumerate(*capture, WC_ENUMERATE_PATTERN_ONLY, NULL, &error) == WC_OK);
    for (tries = 0; tries < 1000; ++tries) {
        REQUIRE(wc_get_catalog(*capture, &catalog, &error) == WC_OK);
        if (catalog.state != WC_CATALOG_IN_PROGRESS) {
            break;
        }
        WAIT_MS(5);
    }
    REQUIRE(catalog.state == WC_CATALOG_READY && catalog.device_count == 1);
    REQUIRE(wc_get_device(*capture, catalog.catalog_id, 0, &device, &error) == WC_OK);
    REQUIRE(device.kind == WC_DEVICE_TEST_PATTERN);
    REQUIRE(wc_start(*capture, &device.selection, NULL, NULL, &error) == WC_OK);
    for (tries = 0; tries < 1000 && frame == NULL; ++tries) {
        REQUIRE(wc_take_latest(*capture, &frame, &error) >= 0);
        WAIT_MS(5);
    }
    REQUIRE(frame != NULL);
    REQUIRE(wc_frame_view(frame, &frame_info, &pixels, &error) == WC_OK);
    REQUIRE(frame_info.width == 640 && frame_info.height == 480 && pixels[3] == 255);
    wc_frame_release(frame);
    return 0;
}

int main(void) {
    wc_capture* running = NULL;
    wc_capture* given_up = NULL;
    LIBRARY_HANDLE library = FIND_LIBRARY();
    int i;

    wc_init_error(&error);
    REQUIRE(wc_abi_version() == WC_ABI_VERSION);
    if (run(&running) != 0 || run(&given_up) != 0) {
        return 1;
    }
    /* Once a capture exists, the library must stay loaded, however often it is freed. */
    for (i = 0; i < 20; ++i) {
        FREE_LIBRARY(library);
    }
    REQUIRE(FIND_LIBRARY() == library);
    REQUIRE(wc_retired_count() == 0);
    wc_retire(&given_up);
    REQUIRE(given_up == NULL);
    puts("OK");
    return 0;
}
