# Webcam Interface

A library that reads live webcam video on Windows, and on Linux as an experimental version. It is written in C++20 and offers a plain C interface in one DLL, so C, C++ and most other languages can use it. It does not depend on any game engine.

- Lists your cameras and starts or stops the one you choose
- Reads YUY2, NV12, MJPEG and RGB32 video through Windows Media Foundation, or V4L2 on Linux
- Gives you plain RGBA pictures, always the newest one
- Never makes your program wait for a camera
- Reports a lost camera and lets you start again
- Has a built-in test pattern, so you can try it without a camera
- Comes with **Webcam Viewer**, a small window that shows the picture. See [docs/VIEWER.md](docs/VIEWER.md)

**Looking for the Godot version?** It is no longer developed here, but it still works. Get it from the [v0.1.0 release](https://github.com/IWatchSheep/godot-webcam-windows-preview/releases/tag/v0.1.0).

## Privacy

- The camera stays off until your program starts it.
- Pictures are kept in memory only. The library never saves or sends them.
- It does not use the microphone.

## Download

Once a version is published, its ready-made Windows files are on the [Releases page](https://github.com/IWatchSheep/WebcamInterface/releases): the viewer to try your camera, and the SDK for your own programs. They are not signed, so Windows may warn you. For Linux there is only the source code.

## Build it

Windows 11 is the main system. Windows 10 (Pro 22H2) was tested on one PC. Linux is experimental until it has been tested on a real PC with a real camera.

You need 64-bit Windows, [CMake](https://cmake.org/download/) 4.2 or newer, and Visual Studio 2026 with the **Desktop development with C++** tools. Open PowerShell in the project folder and run:

```powershell
cmake -S . -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release -j 3 --output-on-failure
```

The tests never list or open a real camera. For an older Visual Studio, change the `-G` name; CMake 3.20 is then enough.

**On Ubuntu 26.04:**

```sh
sudo apt install g++ make cmake pkg-config libturbojpeg0-dev
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DWEBCAM_LINUX_MJPEG=ON
cmake --build build --parallel
ctest --test-dir build -j 3 --output-on-failure
```

Without `WEBCAM_LINUX_MJPEG=ON`, the library needs no extra package but cannot read MJPEG cameras. Your user must be in the group `video` to use a camera.

## Try it

This shows the built-in test pattern for 3 seconds and prints its size and speed. It does not use a camera:

```powershell
build\Release\capture_probe.exe
```

To try a camera, list the devices first, then choose one by its exact name. This way a changed order can never turn on the wrong camera:

```powershell
build\Release\capture_probe.exe --cameras --list
build\Release\capture_probe.exe --camera "Name from the list"
```

The second command turns the camera on for about 3 seconds. Pictures are not saved. If two cameras have the same name, unplug one of them. A camera whose name is too long for the list (over 255 bytes) cannot be chosen this way.

`capture_probe` prints `OK` and ends with exit code 0 only if frames kept arriving until the end and the capture closed properly.

## Use it in your own program

Put the files you need into one folder:

```powershell
cmake --install build --config Release --prefix out/sdk --component sdk
```

CMake projects can then use `find_package(WebcamInterface)`, see [docs/SDK.md](docs/SDK.md). Otherwise, add `include` to your include folders, link `lib/webcam_interface.lib`, and keep `bin/webcam_interface.dll` next to your program. This C program runs the test pattern and prints the size of each picture:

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

    /* The test pattern is the last device. Check the kind, so a camera is never turned on by mistake. */
    wc_init_device(&device);
    if (catalog.device_count == 0 ||
        wc_get_device(capture, catalog.catalog_id, catalog.device_count - 1, &device, NULL) != WC_OK ||
        device.kind != WC_DEVICE_TEST_PATTERN ||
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

## Test status

**Checked by automatic tests, without a camera:** listing and choosing devices, starting, stopping and starting again, lost and frozen cameras, cameras that never answer, colour conversion, the C interface and the DLL. Real Media Foundation reads generated YUY2, NV12 and MJPEG files. RGB32 is tested with simulated frames. The viewer's window is tested with fake cameras.

**Checked on Linux, with a virtual camera only:** Ubuntu 26.04 in an emulated PC, with the `vivid` camera of the Linux kernel. Colours were right in YUY2, NV12 and RGB32. Ten starts in a row, a busy camera, unplugging and plugging in again, and refusing a replaced camera worked. The viewer showed the picture on X11. No real camera, no MJPEG camera and no Wayland desktop has been tried on Linux.

**Checked with a real camera, but only in the older Godot version:** one USB webcam on one PC (640x480, YUY2, 30 fps).

**First test with a real camera in this version:** one USB webcam delivered frames for 3 seconds (640x480, YUY2) and closed properly. The packaged viewer then showed its live picture, tried by hand. The camera needs `assume_progressive`, and sends 15 instead of the offered 30 frames per second. A tool that does not use this library measured the same rate, so the library was not the cause. See [docs/HARDWARE_TESTS.md](docs/HARDWARE_TESTS.md).

**Checked on a second PC with Windows 10 and a Blackweb webcam (2026-12-30):** stopping and starting again in the same program, 30 minutes without a break, unplugging the camera while it runs and plugging it back in, a camera that another program is using, and one that Windows privacy settings block. The viewer was started and stopped ten times, unplugged and closed while running, by hand. In bright light this camera sends about 24 instead of the offered 30 frames per second, also without this library. That is just under the limit of 80 %. On Windows 10, each new start of the camera used to keep 17 more Windows handles, also without this library. **This is solved** for programs that start one capture again and again: on 2026-12-31 the library lost no handles there in 20 starts in a row. The formal test was not passed that time, because the camera sent only 15 frames per second. On the Windows 11 PC no handles were ever lost.

**Final tests on the Windows 11 PC (2026-12-31):** 20 starts in a row and 30 minutes without a break at 29.9 of 30 frames per second, without losing handles or memory. Three times unplugged and plugged in again, the camera was listed about 1.1 seconds after Windows reported it and gave its first picture 4.4 seconds after the start, which is within the limit of 5 seconds, but only just. A camera that another program uses, or that the privacy settings block, gives a clear error within 0.2 seconds and works again afterwards. The viewer and its colours were judged by hand. The separate example program `frame_example` read live pictures through the SDK. In dim light this camera sends only 15 pictures per second, which is the likely reason for the slower earlier tests.

**Short repetition on the Windows 10 PC (2026-12-31), with the same files:** 20 starts in a row at 29.3 to 29.8 of 30 frames per second, without losing handles or memory, so the formal test is now passed there too. Once unplugged and plugged in again, the camera gave its first picture 0.3 seconds after the start. The viewer was started and stopped ten times and closed while running, by hand. The 30-minute run was not repeated there.

**Not checked yet with a real camera in this version:**

- The ready-made ZIP files on a PC without Visual Studio
- Real NV12, MJPEG and RGB32 cameras, and more than one camera

The full list of what remains is in [docs/RELEASE_CHECKLIST.md](docs/RELEASE_CHECKLIST.md).

## Good to know

- It prefers 640x480. If the camera does not offer it, it picks another size.
- One camera at a time in each program. The test pattern can run beside it.
- It has no sound, recording or deinterlacing, and you cannot choose the picture size or frame rate yet.
- Once used, the DLL stays loaded until your program ends.
- Keep one capture and start it again and again, instead of creating a new one for each start. On Windows 10 a new capture each time may still cost handles.
- Speed has not been measured or tuned yet.

See [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) for how it works.

## Licence

This project is released into the public domain under [The Unlicense](LICENSE). You can use, change, share and sell it freely, and you do not have to give credit. It includes no third-party code. The viewer uses Qt, which has its own licence, see [docs/VIEWER.md](docs/VIEWER.md).
