/* A program made for version 1.0 of the C interface. It includes only the header copy in this folder,
 * which must never change. It runs with the newest DLL and only shows the test pattern.
 * Guard bytes behind every struct show whether the DLL writes more than version 1.0 knew. */

#include "capture_api.h"

#include <stdio.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#define WAIT_MS(time) Sleep(time)
#else
#include <unistd.h>
#define WAIT_MS(time) usleep((time) * 1000)
#endif

#define GUARD_BYTES 256
#define GUARDED(type) struct { type value; unsigned char guard[GUARD_BYTES]; }

#define REQUIRE(condition) \
    do { if (!(condition)) { printf("line %d: %s: %s\n", __LINE__, #condition, error.value.message); return 1; } } while (0)

static GUARDED(wc_error) error;
static GUARDED(wc_catalog) catalog;
static GUARDED(wc_device) device;
static GUARDED(wc_status) status;
static GUARDED(wc_frame_info) frame_info;

static int intact(const unsigned char* guard) {
    int i;
    for (i = 0; i < GUARD_BYTES; ++i) {
        if (guard[i] != 0xA5) {
            return 0;
        }
    }
    return 1;
}

int main(void) {
    wc_create_info info;
    wc_capture* capture = NULL;
    wc_frame* frame = NULL;
    const uint8_t* pixels = NULL;
    int tries;

    memset(error.guard, 0xA5, GUARD_BYTES);
    memset(catalog.guard, 0xA5, GUARD_BYTES);
    memset(device.guard, 0xA5, GUARD_BYTES);
    memset(status.guard, 0xA5, GUARD_BYTES);
    memset(frame_info.guard, 0xA5, GUARD_BYTES);
    wc_init_error(&error.value);
    wc_init_create_info(&info);
    wc_init_catalog(&catalog.value);
    wc_init_device(&device.value);
    wc_init_status(&status.value);
    wc_init_frame_info(&frame_info.value);

    REQUIRE((wc_abi_version() >> 16) == WC_ABI_MAJOR);
    REQUIRE((wc_abi_version() & 0xFFFFu) >= WC_ABI_MINOR);
    REQUIRE(wc_create(&info, &capture, &error.value) == WC_OK);
    REQUIRE(wc_enumerate(capture, WC_ENUMERATE_PATTERN_ONLY, NULL, &error.value) == WC_OK);
    for (tries = 0; tries < 1000; ++tries) {
        REQUIRE(wc_get_catalog(capture, &catalog.value, &error.value) == WC_OK);
        if (catalog.value.state != WC_CATALOG_IN_PROGRESS) {
            break;
        }
        WAIT_MS(5);
    }
    REQUIRE(catalog.value.state == WC_CATALOG_READY && catalog.value.device_count == 1);
    REQUIRE(wc_get_device(capture, catalog.value.catalog_id, 0, &device.value, &error.value) == WC_OK);
    REQUIRE(device.value.struct_size == sizeof(wc_device));
    REQUIRE(device.value.kind == WC_DEVICE_TEST_PATTERN);
    REQUIRE(wc_start(capture, &device.value.selection, NULL, NULL, &error.value) == WC_OK);
    for (tries = 0; tries < 1000 && frame == NULL; ++tries) {
        REQUIRE(wc_take_latest(capture, &frame, &error.value) >= 0);
        WAIT_MS(5);
    }
    REQUIRE(frame != NULL);
    REQUIRE(wc_frame_view(frame, &frame_info.value, &pixels, &error.value) == WC_OK);
    REQUIRE(frame_info.value.width == 640 && frame_info.value.height == 480 && pixels[3] == 255);
    wc_frame_release(frame);
    REQUIRE(wc_get_status(capture, &status.value, &error.value) == WC_OK);
    REQUIRE(status.value.has_format == 1 && status.value.format.kind == WC_DEVICE_TEST_PATTERN);

    REQUIRE(intact(error.guard) && intact(catalog.guard) && intact(device.guard));
    REQUIRE(intact(status.guard) && intact(frame_info.guard));
    for (tries = 0; tries < 1000 && capture != NULL; ++tries) {
        REQUIRE(wc_try_destroy(&capture, &error.value) == WC_OK || error.value.code == WC_ERROR_BUSY);
        WAIT_MS(5);
    }
    REQUIRE(capture == NULL);
    puts("OK");
    return 0;
}
