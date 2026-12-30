/* Compiled as C and as C++. Fails to compile if a published layout ever changes. */
#include "webcam_interface/capture_api.h"

#include <stddef.h>

#ifdef __cplusplus
#define WC_CHECK(condition) static_assert(condition, #condition)
#else
#define WC_CHECK(condition) _Static_assert(condition, #condition)
#endif

WC_CHECK(sizeof(wc_error) == 272);
WC_CHECK(offsetof(wc_error, message) == 16);
WC_CHECK(sizeof(wc_create_info) == 16);
WC_CHECK(sizeof(wc_selection) == 16);
WC_CHECK(sizeof(wc_catalog) == 296);
WC_CHECK(offsetof(wc_catalog, catalog_id) == 8);
WC_CHECK(offsetof(wc_catalog, status) == 24);
WC_CHECK(sizeof(wc_device) == 328);
WC_CHECK(offsetof(wc_device, selection) == 8);
WC_CHECK(offsetof(wc_device, name) == 32);
WC_CHECK(offsetof(wc_device, identity) == 288); /* The size in version 1.0 */
WC_CHECK(offsetof(wc_device, identity_kind) == 320);
WC_CHECK(sizeof(wc_options) == 48);
WC_CHECK(offsetof(wc_options, width) == 20);
WC_CHECK(sizeof(wc_format) == 64);
WC_CHECK(sizeof(wc_status) == 392);
WC_CHECK(offsetof(wc_status, session_id) == 8);
WC_CHECK(offsetof(wc_status, frame_age_ns) == 24);
WC_CHECK(offsetof(wc_status, frames_skipped) == 40);
WC_CHECK(offsetof(wc_status, format) == 56);
WC_CHECK(offsetof(wc_status, error) == 120);
WC_CHECK(sizeof(wc_frame_info) == 64);
WC_CHECK(offsetof(wc_frame_info, data_bytes) == 32);
WC_CHECK(offsetof(wc_frame_info, receive_ns) == 56);
