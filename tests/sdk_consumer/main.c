#include <webcam_interface/capture_api.h>

#include <stdio.h>

int main(void) {
    wc_create_info info;
    wc_error error;
    wc_capture* capture = NULL;

    wc_init_create_info(&info);
    wc_init_error(&error);
    if (wc_abi_version() != WC_ABI_VERSION || wc_create(&info, &capture, &error) != WC_OK) {
        printf("Failed: %s\n", error.message);
        return 1;
    }
    wc_retire(&capture);
    puts("C OK");
    return 0;
}
