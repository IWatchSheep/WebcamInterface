# Changes

## 1.0.0, not released yet

**Library**

- New: `wc_device.identity` recognises a camera again after a new listing or a restart. The interface is now version 1.1. Programs made for 1.0 work with the new DLL without a rebuild.
- New: Linux with V4L2 (YUY2, NV12 and RGB32, and MJPEG with libjpeg-turbo). Tested with a virtual camera only.
- A failed listing, a frozen camera and a permanent failure can no longer be missed.

**Programs**

- New: Webcam Viewer, a window for cameras and the test pattern.
- `capture_probe` can repeat a capture (`--repeat`), wait for an unplugged camera (`--wait-for-return`), and prints handles and memory.
- `capture_probe` chooses a camera only by its exact name.

**SDK**

- New: `find_package(WebcamInterface)`, a ZIP for programs that use the library, and CMake presets.
