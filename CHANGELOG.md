# Changes

## 1.0.0-rc.1, prerelease, 2026-12-31

The packages have not been tested on a PC without Visual Studio yet (H12). The ready-made files are for Windows only.

**Library**

- New: `wc_device.identity` recognises a camera again after a new listing or a restart, and `identity_kind` says how reliably. The interface is now version 1.1. Programs made for 1.0 work with the new DLL without a rebuild.
- New: Linux with V4L2 (YUY2, NV12 and RGB32, and MJPEG with libjpeg-turbo). Tested with a virtual camera only.
- Linux: a camera that was replaced after the list was made is never started by mistake.
- Linux: nothing starts if the library cannot be kept loaded.
- Windows: a capture keeps COM started between its camera sessions. This stops the loss of 17 handles per start on Windows 10, if the program starts the same capture again. Confirmed there with a real camera.
- A failed listing, a frozen camera and a permanent failure can no longer be missed.

**Programs**

- New: Webcam Viewer, a window for cameras and the test pattern.
- New: `camera_rate_check` finds out why a camera is slower than it offers. Windows only, not in the SDK.
- New: `lifecycle_check` repeats parts of a capture's life and counts handles by type, with and without this library. Windows only, not in the SDK.
- New: a test kit for trying the finished packages on another PC.
- `capture_probe` can repeat a capture (`--repeat`), wait for an unplugged camera (`--wait-for-return`), prints handles and memory, and judges their growth in runs over 15 minutes. It never starts another camera with the same name.
- `capture_probe --wait-for-return` measures how long the library needs to list a camera again from the moment Windows reports it, instead of from its own request. Only notices about exactly the chosen camera count, and an unclear measurement is reported as uncertain. The limit of 15 seconds is unchanged.
- Fixed: `check_pc.ps1` in the test kit could report good checksums when they could not be computed at all.
- Fixed: the viewer package lacked one licence text, of a small part of Qt (XSVG, HPND-sell-variant).
- The test kit guides through the final tests (`FINAL_TESTS.cmd`).
- The test kit compares each result with the limits, and judges recovery apart from the frame rate.
- `capture_probe` chooses a camera only by its exact name.
- `capture_probe` and `lifecycle_check` wait until a closed capture is really freed before they measure, and fail if that is not confirmed within 10 seconds.

**SDK**

- New: `find_package(WebcamInterface)`, a ZIP for programs that use the library, and CMake presets.
