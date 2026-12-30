#pragma once

/* C interface of webcam_interface.dll and libwebcam_interface.so, for C99 and C++.
 *
 * Rules for every function:
 * - It never waits for a camera, a driver or a thread to end. Poll for the outcome instead. It may
 *   still take short locks and allocate or free memory, so do not call it from a render thread or
 *   count on it to fit in a frame. wc_frame_release is lock-free, but may free a large block.
 * - Do not call it from DllMain or from the destructor of a static object.
 * - No C++ exception leaves the library, and the library never calls back into the host.
 * - It may be called from any thread. Calls on one capture run one after another. wc_try_destroy
 *   and wc_retire must not overlap another call that uses the same capture, and wc_frame_release
 *   must not overlap another use of the same frame.
 * - "error" may be NULL. Otherwise it is filled on every call, also with WC_OK. If its struct_size
 *   is wrong, nothing is written to it and the call returns WC_ERROR_INVALID_ARGUMENT.
 * - New handles returned through "out_..." are set to NULL unless the result is WC_OK. This does
 *   not apply to the capture given to wc_try_destroy, which stays valid unless the result is WC_OK.
 * - NULL, wrong sizes, unknown input values and non-zero reserved input fields are refused. A
 *   handle that was already given up, or any other invalid pointer, cannot be detected. Never use
 *   a handle after wc_retire or a successful wc_try_destroy.
 *
 * Rules for every struct with struct_size:
 * - Prepare it with its wc_init_... function. That code is compiled into the host, so it always
 *   uses the size the host knows.
 * - Every 1.x library accepts every size that an earlier 1.x version published, and never reads or
 *   writes past the size it was given. A later 1.x version may only add fields at the end.
 *   wc_error, wc_selection and wc_format are used inside other structs, so they never change.
 * - A host treats an output value it does not know as "unknown", not as an error.
 * - Text is UTF-8, always ends with 0, and is cut only between characters.
 */

#include <stdint.h>
#include <string.h>

#include "export.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The major number changes when old hosts would break. The minor number changes for additions. */
#define WC_ABI_MAJOR 1u
#define WC_ABI_MINOR 1u
#define WC_ABI_VERSION ((WC_ABI_MAJOR << 16) | WC_ABI_MINOR)

#define WC_TEXT_BYTES 256
#define WC_IDENTITY_BYTES 32
/* Frames the whole process may hold at once. This does not limit the library's other memory. */
#define WC_MAX_HELD_FRAMES 8u
/* Captures the process may have at once, counting those given up but not yet freed. */
#define WC_MAX_CAPTURES 16u

typedef struct wc_capture wc_capture;
typedef struct wc_frame wc_frame;

/* Results. 0 and above are not errors. */
typedef int32_t wc_result;
#define WC_OK 0
#define WC_NO_NEW_FRAME 1
#define WC_ERROR_INVALID_ARGUMENT (-1)
#define WC_ERROR_BUSY (-2)             /* Something else must finish first. Try again later. */
#define WC_ERROR_STALE_SELECTION (-3)  /* List the devices again. */
#define WC_ERROR_UNSUPPORTED (-4)
#define WC_ERROR_TOO_MANY_FRAMES (-5)  /* Release a held frame first. */
#define WC_ERROR_SOURCE_LOST (-6)      /* For example, the camera was unplugged. */
#define WC_ERROR_CAPTURE_FAILED (-7)
#define WC_ERROR_RESTART_REQUIRED (-8) /* Cameras cannot be used again in this process. */
#define WC_ERROR_OUT_OF_MEMORY (-9)
#define WC_ERROR_INTERNAL (-10)

typedef uint32_t wc_device_kind;
#define WC_DEVICE_NONE 0u
#define WC_DEVICE_TEST_PATTERN 1u
#define WC_DEVICE_CAMERA 2u
#define WC_DEVICE_DISPLAY 3u /* Reserved for a later version */

/* What wc_device.identity is made from. */
typedef uint32_t wc_identity_kind;
#define WC_IDENTITY_UNKNOWN 0u
/* The device's own serial number, so it is also recognised in another port. Some makers give the same
 * number to every camera of a model. Devices with equal numbers in one list get WC_IDENTITY_PLACE. */
#define WC_IDENTITY_DEVICE 1u
/* The model and the port. It changes in another port, and another camera of the same model in the
 * same port looks the same. Do not turn on a camera by itself because of it. */
#define WC_IDENTITY_PLACE 2u

/* What to list, combined with |. The test pattern is always asked for, and is last when listed. Check
 * wc_device.kind before starting a device, so that you never turn on a camera by mistake. */
typedef uint32_t wc_enumerate_flags;
#define WC_ENUMERATE_PATTERN_ONLY 0u /* Makes no camera call */
#define WC_ENUMERATE_CAMERAS 1u
#define WC_ENUMERATE_DISPLAYS 2u /* WC_ERROR_UNSUPPORTED in this version */

typedef uint32_t wc_catalog_state;
#define WC_CATALOG_NONE 0u
#define WC_CATALOG_IN_PROGRESS 1u
/* The list can be used. A status other than WC_OK is then only a warning: one kind of device could
 * not be listed, and status says why. Show it, and still offer the devices that are in the list. With
 * WC_ERROR_RESTART_REQUIRED, cameras stay unavailable but the test pattern still works. */
#define WC_CATALOG_READY 2u
#define WC_CATALOG_FAILED 3u /* Nothing could be listed */

typedef uint32_t wc_capture_state;
#define WC_STATE_IDLE 0u
#define WC_STATE_STARTING 1u
#define WC_STATE_RUNNING 2u
#define WC_STATE_STOPPING 3u
#define WC_STATE_ERROR 4u /* Failed, and cleanup is finished. A new start is allowed. */

typedef uint32_t wc_freshness;
#define WC_FRESHNESS_WAITING 0u
#define WC_FRESHNESS_NO_FRAME 1u
#define WC_FRESHNESS_FRESH 2u
#define WC_FRESHNESS_STALE 3u /* Do not show the picture as live */
#define WC_FRESHNESS_INVALID_TIME 4u
/* The source works and its picture has not changed, so the last frame is still right. For a still
 * desktop in a later version. Cameras never report it. */
#define WC_FRESHNESS_UNCHANGED 5u

/* 0 means "automatic" in options and "not applicable" in a format. */
#define WC_MATRIX_AUTO 0u
#define WC_MATRIX_BT601 1u
#define WC_MATRIX_BT709 2u
#define WC_RANGE_AUTO 0u
#define WC_RANGE_LIMITED 1u
#define WC_RANGE_FULL 2u
#define WC_CHROMA_AUTO 0u /* Smooth */
#define WC_CHROMA_SMOOTH 1u
#define WC_CHROMA_REPLICATE 2u

#define WC_ORIGIN_NONE 0u
#define WC_ORIGIN_DECLARED 1u
#define WC_ORIGIN_ASSUMED 2u
#define WC_ORIGIN_CHOSEN 3u

#define WC_CAMERA_FORMAT_NONE 0u /* Not a camera */
#define WC_CAMERA_FORMAT_OTHER 1u
#define WC_CAMERA_FORMAT_RGB32 2u
#define WC_CAMERA_FORMAT_YUY2 3u
#define WC_CAMERA_FORMAT_NV12 4u
#define WC_CAMERA_FORMAT_MJPEG 5u

#define WC_PIXEL_RGBA8 1u     /* Bytes R, G, B, A. A is always 255. */

/* How the full-range R, G and B values are gamma-coded. transfer_origin says whether the source
 * declared it. Cameras report sRGB with WC_ORIGIN_ASSUMED: a sensible guess, not a measurement. */
#define WC_TRANSFER_UNKNOWN 0u
#define WC_TRANSFER_SRGB 1u

typedef struct wc_error {
    uint32_t struct_size;
    wc_result code;
    int32_t native_code; /* Windows: HRESULT. Linux: -errno. 0 if there is none. */
    uint32_t message_truncated;
    char message[WC_TEXT_BYTES]; /* Never empty for an error */
} wc_error;

typedef struct wc_create_info {
    uint32_t struct_size;
    uint32_t abi_version; /* WC_ABI_VERSION the host was compiled with */
    uint32_t reserved[2];
} wc_create_info;

/* Copied from a wc_device. Refused after any newer listing, and by any other capture. */
typedef struct wc_selection {
    uint64_t catalog_id;
    uint64_t device_id;
} wc_selection;

typedef struct wc_catalog {
    uint32_t struct_size;
    wc_catalog_state state;
    uint64_t catalog_id; /* Unique in the process, never reused */
    uint32_t device_count;
    uint32_t reserved;
    wc_error status;
} wc_catalog;

typedef struct wc_device {
    uint32_t struct_size;
    wc_device_kind kind;
    wc_selection selection;
    uint32_t name_truncated;
    uint32_t reserved;
    char name[WC_TEXT_BYTES]; /* Two devices may have the same name */
    /* Since 1.1. Recognises a device in another list or process, as far as identity_kind says. All 0
     * means unknown. It is a hash, so it does not show the system's device path. */
    uint8_t identity[WC_IDENTITY_BYTES];
    wc_identity_kind identity_kind;
    uint32_t reserved_2;
} wc_device;

typedef struct wc_options {
    uint32_t struct_size;
    uint32_t matrix;
    uint32_t range;
    uint32_t chroma;
    uint32_t assume_progressive; /* 0 or 1 */
    /* 0 means automatic. This version refuses anything else with WC_ERROR_UNSUPPORTED. */
    uint32_t width;
    uint32_t height;
    uint32_t rate_numerator;
    uint32_t rate_denominator;
    uint32_t reserved[3];
} wc_options;

typedef struct wc_format {
    /* Every kind of source */
    wc_device_kind kind;
    uint32_t width;
    uint32_t height;
    uint32_t rate_numerator; /* 0 when unknown or, as for a display, not fixed */
    uint32_t rate_denominator;
    uint32_t pixel_format;
    uint32_t transfer;
    uint32_t transfer_origin;
    /* Cameras and the test pattern. 0 for a display. */
    uint32_t camera_format;    /* What the camera sends */
    uint32_t delivered_format; /* What reaches the colour converter */
    uint32_t matrix;
    uint32_t matrix_origin;
    uint32_t range;
    uint32_t range_origin;
    uint32_t chroma;
    uint32_t progressive_assumed;
} wc_format;

typedef struct wc_status {
    uint32_t struct_size;
    wc_capture_state state;
    int64_t session_id; /* Unique in the process, never reused. 0 before the first start. */
    uint32_t cleanup_confirmed;
    wc_freshness freshness;
    int64_t frame_age_ns; /* -1 when there is no frame */
    uint64_t frames_taken;
    /* Gaps seen between taken frames. The true number can be higher: frames replaced after the
     * last taken one are not counted. */
    uint64_t frames_skipped;
    wc_device_kind kind; /* Of this session */
    uint32_t has_format;
    wc_format format;
    wc_error error; /* Background failure of this session, or the cleanup step it waits for */
} wc_status;

typedef struct wc_frame_info {
    uint32_t struct_size;
    uint32_t width;
    uint32_t height;
    uint32_t stride_bytes; /* Rows run top-down. Always use this, not width * 4. */
    uint32_t pixel_format;
    uint32_t transfer;
    uint32_t transfer_origin;
    uint32_t reserved;
    uint64_t data_bytes;
    int64_t session_id;
    int64_t sequence;   /* Rises within a session. A gap means skipped frames. */
    int64_t receive_ns; /* When the library received it. Compare only with wc_clock_now_ns. */
} wc_frame_info;

static inline void wc_init_error(wc_error* value) {
    memset(value, 0, sizeof(*value));
    value->struct_size = (uint32_t)sizeof(*value);
}
static inline void wc_init_create_info(wc_create_info* value) {
    memset(value, 0, sizeof(*value));
    value->struct_size = (uint32_t)sizeof(*value);
    value->abi_version = WC_ABI_VERSION;
}
static inline void wc_init_catalog(wc_catalog* value) {
    memset(value, 0, sizeof(*value));
    value->struct_size = (uint32_t)sizeof(*value);
    wc_init_error(&value->status);
}
static inline void wc_init_device(wc_device* value) {
    memset(value, 0, sizeof(*value));
    value->struct_size = (uint32_t)sizeof(*value);
}
static inline void wc_init_options(wc_options* value) {
    memset(value, 0, sizeof(*value));
    value->struct_size = (uint32_t)sizeof(*value);
}
static inline void wc_init_status(wc_status* value) {
    memset(value, 0, sizeof(*value));
    value->struct_size = (uint32_t)sizeof(*value);
    wc_init_error(&value->error);
}
static inline void wc_init_frame_info(wc_frame_info* value) {
    memset(value, 0, sizeof(*value));
    value->struct_size = (uint32_t)sizeof(*value);
}

/* Call this first. The host needs the same major number and at least its own minor number. */
WC_API uint32_t WC_CALL wc_abi_version(void);
/* The clock behind receive_ns: monotonic nanoseconds with no defined start. Not wall time. */
WC_API int64_t WC_CALL wc_clock_now_ns(void);

/* Keeps the DLL loaded until the process ends, then creates an idle capture. No camera call. The
 * first call also starts the cleanup thread, so make it while the host is loading.
 * WC_ERROR_BUSY at the limit of WC_MAX_CAPTURES. */
WC_API wc_result WC_CALL wc_create(
    const wc_create_info* info, wc_capture** out_capture, wc_error* error);

/* Starts listing devices. Accepting the request makes every earlier selection stale. A refused
 * request changes nothing. Problems after that are reported by the catalog.
 * WC_ERROR_BUSY while this capture is listing or has not finished stopping. With
 * WC_ENUMERATE_CAMERAS, also while another capture uses cameras. */
WC_API wc_result WC_CALL wc_enumerate(
    wc_capture* capture, wc_enumerate_flags flags, uint64_t* out_catalog_id, wc_error* error);
WC_API wc_result WC_CALL wc_get_catalog(
    wc_capture* capture, wc_catalog* out_catalog, wc_error* error);
/* index runs from 0 to device_count - 1. */
WC_API wc_result WC_CALL wc_get_device(
    wc_capture* capture, uint64_t catalog_id, uint32_t index, wc_device* out_device,
    wc_error* error);

/* The only call that turns a camera on. WC_OK means accepted; poll wc_get_status for the rest.
 * WC_ERROR_BUSY while the list is still being made, and until the previous session of this capture
 * has finished, whatever its kind.
 * options may be NULL for the defaults. */
WC_API wc_result WC_CALL wc_start(
    wc_capture* capture, const wc_selection* selection, const wc_options* options,
    int64_t* out_session_id, wc_error* error);
/* Asks to stop. No new frame can be taken once this returns. Frames already taken stay valid.
 * The camera is off when cleanup_confirmed is 1. A new start is possible a moment later, when the
 * state is also WC_STATE_IDLE or WC_STATE_ERROR. WC_OK when nothing is running. */
WC_API wc_result WC_CALL wc_stop(wc_capture* capture, wc_error* error);
WC_API wc_result WC_CALL wc_get_status(
    wc_capture* capture, wc_status* out_status, wc_error* error);

/* Takes the newest frame, once. At the held-frame limit nothing is taken and capture goes on. */
WC_API wc_result WC_CALL wc_take_latest(
    wc_capture* capture, wc_frame** out_frame, wc_error* error);
/* The pixels never change and stay valid until wc_frame_release, even after the capture is gone. */
WC_API wc_result WC_CALL wc_frame_view(
    const wc_frame* frame, wc_frame_info* out_info, const uint8_t** out_data, wc_error* error);
/* From any thread. NULL is ignored. */
WC_API void WC_CALL wc_frame_release(wc_frame* frame);

/* Asks to stop. If cleanup is proven, hands the capture to the cleanup thread, which frees it soon
 * after, and sets the handle to NULL.
 * WC_ERROR_BUSY leaves the handle valid: call again later, or give up with wc_retire. */
WC_API wc_result WC_CALL wc_try_destroy(wc_capture** capture, wc_error* error);
/* Asks to stop, hands the capture to the library for good and sets the handle to NULL.
 * Cannot fail and never waits. */
WC_API void WC_CALL wc_retire(wc_capture** capture);
/* How many captures that were given up have not been freed yet.
 * Before exit, poll this for a limited time. Exiting anyway is safe. */
WC_API uint32_t WC_CALL wc_retired_count(void);

#ifdef __cplusplus
}
#endif
