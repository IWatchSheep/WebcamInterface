# Webcam Interface for Windows

A library that reads live webcam video on Windows. It is written in C++20 and offers a plain C interface in one DLL, so C, C++ and most other languages can use it. It does not depend on any game engine.

- Lists your cameras and starts or stops the one you choose
- Reads YUY2, NV12, MJPEG and RGB32 video through Windows Media Foundation
- Gives you plain RGBA pictures, always the newest one
- Never makes your program wait for a camera
- Recovers when a camera is unplugged, so you can plug it back in and start again
- Has a built-in test pattern, so you can try it without a camera

**Looking for the Godot version?** It is no longer developed here, but it still works. Get it from the [v0.1.0 release](https://github.com/IWatchSheep/godot-webcam-windows-preview/releases/tag/v0.1.0).

## Privacy

- The camera stays off until your program starts it.
- Pictures are kept in memory only. The library never saves or sends them.
- It does not use the microphone.

## Build it

You need 64-bit Windows 11, [CMake](https://cmake.org/download/) 4.2 or newer, and Visual Studio 2026 with the **Desktop development with C++** tools. Open PowerShell in the project folder and run:

```powershell
cmake -S . -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release -j 3 --output-on-failure
```

The tests never list or open a real camera. For an older Visual Studio, change the `-G` name; CMake 3.20 is then enough.

## Try it

This shows the built-in test pattern for 3 seconds and prints its size and speed. It does not use a camera:

```powershell
build\Release\capture_probe.exe
```

To try a camera, list the devices first, then choose one by its number:

```powershell
build\Release\capture_probe.exe --cameras --list
build\Release\capture_probe.exe --cameras --device 0
```

The second command turns the camera on for 3 seconds. Pictures are not saved.

## Use it in your own program

Put the files you need into one folder:

```powershell
cmake --install build --config Release --prefix out/sdk
```

Add `include` to your include folders, link `lib/webcam_interface.lib`, and keep `bin/webcam_interface.dll` next to your program. This C program runs the test pattern and prints the size of each picture:

```c
#include <webcam_interface/capture_api.h>

#include <stdio.h>
#include <windows.h>

int main(void) {
    wc_capture* capture = NULL;
    wc_create_info info;
    wc_catalog catalog;
    wc_device device;
    int i;

    wc_init_create_info(&info);
    if (wc_create(&info, &capture, NULL) != WC_OK) {
        return 1;
    }

    /* WC_ENUMERATE_CAMERAS also lists real cameras. */
    wc_init_catalog(&catalog);
    wc_enumerate(capture, WC_ENUMERATE_PATTERN_ONLY, NULL, NULL);
    do {
        Sleep(5);
        wc_get_catalog(capture, &catalog, NULL);
    } while (catalog.state == WC_CATALOG_IN_PROGRESS);

    /* The test pattern is always the last device. */
    wc_init_device(&device);
    if (catalog.device_count == 0 ||
        wc_get_device(capture, catalog.catalog_id, catalog.device_count - 1, &device, NULL) != WC_OK ||
        wc_start(capture, &device.selection, NULL, NULL, NULL) != WC_OK) {
        return 1;
    }

    for (i = 0; i < 100; ++i) {
        wc_frame* frame = NULL;
        if (wc_take_latest(capture, &frame, NULL) == WC_OK) { /* Otherwise there is no new picture */
            wc_frame_info frame_info;
            const uint8_t* pixels = NULL;
            wc_init_frame_info(&frame_info);
            wc_frame_view(frame, &frame_info, &pixels, NULL);
            printf("%lld: %ux%u\n", (long long)frame_info.sequence, frame_info.width, frame_info.height);
            wc_frame_release(frame);
        }
        Sleep(10);
    }

    while (wc_try_destroy(&capture, NULL) == WC_ERROR_BUSY) { /* Wait until the camera is closed */
        Sleep(5);
    }
    return 0;
}
```

Every function can also explain a failure: pass a `wc_error` instead of the last `NULL`. The rules for each function are in [capture_api.h](include/webcam_interface/capture_api.h).

If your program must not wait for the camera to close, call `wc_retire` instead of `wc_try_destroy`.

## If there is no picture

| What you see | What to do |
|---|---|
| A message about interlaced video | Set `assume_progressive` in `wc_options`, or use `--assume-progressive` with `capture_probe`. Some webcams mark normal video as interlaced by mistake |
| The camera is busy or will not start | Close other programs that use it, such as Windows Camera |
| Black looks grey, or dark areas lose detail | Try another `range` in `wc_options` |
| Skin or other colours look slightly wrong | Try another `matrix` in `wc_options` |

## Good to know

- Tested on one PC with one USB webcam (640x480, YUY2, 30 fps), using the Godot version. NV12 and MJPEG were tested with generated video files, and RGB32 with simulated frames, not with real cameras.
- It prefers 640x480. If the camera does not offer it, it picks another size.
- One camera at a time in each program. The test pattern can run beside it.
- It has no sound, recording or deinterlacing, and you cannot choose the picture size or frame rate yet.
- Once used, the DLL stays loaded until your program ends.
- Speed has not been measured or tuned yet.

See [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) for how it works.

## Licence

This project is released into the public domain under [The Unlicense](LICENSE). You can use, change, share and sell it freely, and you do not have to give credit. It includes no third-party code.
