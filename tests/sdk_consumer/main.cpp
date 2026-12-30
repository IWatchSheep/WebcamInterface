#include <webcam_interface/capture_api.h>

#include <chrono>
#include <iostream>
#include <thread>

// Shows the test pattern until ten pictures have arrived.
int main() {
    wc_create_info info;
    wc_init_create_info(&info);
    wc_capture* capture{};
    if (wc_create(&info, &capture, nullptr) != WC_OK ||
        wc_enumerate(capture, WC_ENUMERATE_PATTERN_ONLY, nullptr, nullptr) != WC_OK) {
        return 1;
    }
    wc_catalog catalog;
    wc_init_catalog(&catalog);
    int pictures{};
    bool started{};
    for (int tries = 0; tries < 2000 && pictures < 10; ++tries) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        if (!started) {
            wc_device device;
            wc_init_device(&device);
            wc_get_catalog(capture, &catalog, nullptr);
            started = catalog.state == WC_CATALOG_READY &&
                wc_get_device(capture, catalog.catalog_id, 0, &device, nullptr) == WC_OK &&
                device.kind == WC_DEVICE_TEST_PATTERN &&
                wc_start(capture, &device.selection, nullptr, nullptr, nullptr) == WC_OK;
        }
        wc_frame* frame{};
        if (wc_take_latest(capture, &frame, nullptr) == WC_OK) {
            ++pictures;
            wc_frame_release(frame);
        }
    }
    wc_retire(&capture);
    std::cout << pictures << " pictures\n";
    return pictures == 10 ? 0 : 1;
}
