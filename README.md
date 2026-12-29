# Webcam Interface for Windows

A C++20 library that reads live webcam video on Windows. It does not depend on any game engine.

- Lists your cameras and starts or stops the one you choose
- Reads YUY2, NV12, MJPEG and RGB32 video through Windows Media Foundation
- Gives you plain RGBA pictures, always the newest one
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

## Use it in your own program

In your `CMakeLists.txt`:

```cmake
add_subdirectory(path/to/this/repository webcam_interface)
target_link_libraries(your_program PRIVATE webcam_windows_backend)
```

This example runs the test pattern for a moment and prints the size of each picture:

```cpp
#include "webcam_interface/preview_platform.hpp"

#include <chrono>
#include <iostream>
#include <memory>
#include <thread>

using namespace webcam_interface::windows;

int main() {
    auto platform = std::make_shared<PreviewPlatform>(make_media_foundation_platform());
    platform->set_cameras_included(false); // true also lists real cameras
    CaptureService service(platform);

    if (!service.begin_enumeration()) {
        return 1;
    }
    while (service.catalog().state == CatalogState::in_progress) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    const auto catalog = service.catalog();
    if (catalog.devices.empty()) {
        return 1;
    }

    // The test pattern is always the last device.
    const auto session = service.start(catalog.devices.back().token);
    if (!session) {
        std::cerr << session.status.message << '\n';
        return 1;
    }
    for (int i = 0; i < 100; ++i) {
        if (const auto packet = service.take_latest()) { // empty when there is no new picture
            std::cout << packet->identity.sequence << ": " << packet->frame.width << 'x'
                      << packet->frame.height << '\n';
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return service.stop(*session.value).succeeded ? 0 : 1;
}
```

`stop()` only asks the capture to stop. It has finished when `snapshot()` reports `cleanup_confirmed`.

The example is fine for the test pattern. With a real camera, destroying a `CaptureService` waits until Windows has released the camera, and if a driver never responds, it waits forever. Do not destroy one on a thread that must stay responsive. See [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md#if-you-build-a-dll-around-this-library).

## If there is no picture

| What you see | What to do |
|---|---|
| A message about interlaced video | Set `CaptureOptions::assume_progressive`. Some webcams mark normal video as interlaced by mistake |
| The camera is busy or will not start | Close other programs that use it, such as Windows Camera |
| Black looks grey, or dark areas lose detail | Try another `CaptureOptions::color.range` |
| Skin or other colours look slightly wrong | Try another `CaptureOptions::color.matrix` |

## Good to know

- Tested on one PC with one USB webcam (640x480, YUY2, 30 fps), using the Godot version. NV12 and MJPEG were tested with generated video files, and RGB32 with simulated frames, not with real cameras.
- It prefers 640x480. If the camera does not offer it, it picks another size.
- One camera at a time. No sound, recording or deinterlacing.
- Speed has not been measured or tuned yet.

See [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) for how it works.

## Licence

This project is released into the public domain under [The Unlicense](LICENSE). You can use, change, share and sell it freely, and you do not have to give credit. It includes no third-party code.
