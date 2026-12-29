# Development

## How it works

```text
Camera -> Media Foundation -> C++ colour conversion -> newest-frame slot -> your program
```

| Library | What it holds |
|---|---|
| `webcam_core` | Frames, freshness and the newest-frame slot. Works on any platform |
| `webcam_color` | Capture mode choice and colour conversion. Works on any platform |
| `webcam_windows_backend` | Cameras through Media Foundation, the test pattern and `CaptureService` |

All three are always static libraries. Their C++ types are not meant to cross a DLL boundary.

Rules the code follows:

- Camera work runs on its own threads, so the program does not wait for the camera while it runs.
- Only the newest frame is kept. A slow program skips frames and does not build up a queue.
- Windows is asked for the camera's own video format. The project converts the colours itself, so the result is the same on every PC.
- A session counts as stopped only when Windows has released the camera. If that takes longer than a second, the status message names the step it is waiting for.
- Only one capture can use the camera system at a time. A new one waits up to 5 seconds for an earlier one to close its camera.

## Build options

| Option | Default | What it does |
|---|---|---|
| `WEBCAM_BUILD_WINDOWS_BACKEND` | On for Windows | Builds the camera backend. Needs 64-bit Windows. Turn it off to build only the portable parts |
| `BUILD_TESTING` | On | Builds the tests |

Everything uses the DLL version of the C++ runtime (`/MD`, or `/MDd` in Debug). Do not mix a Debug build into a Release program.

## Tests

The tests use generated pictures and videos. They never list or open a real camera. Build as described in the [README](../README.md), then run:

```powershell
ctest --test-dir build -C Release -j 3 --output-on-failure
```

To test only the portable parts:

```powershell
cmake -S . -B build-portable -G "Visual Studio 18 2026" -A x64 -DWEBCAM_BUILD_WINDOWS_BACKEND=OFF
cmake --build build-portable --config Release --parallel
ctest --test-dir build-portable -C Release -j 3 --output-on-failure
```

Known issue with other compilers: an optimised GCC build reports `-Wmismatched-new-delete` in `tests/yuv_convert_tests.cpp`, where the tests replace `new` and `delete` on purpose. Warnings count as errors, so that test does not build there without allowing this one warning. Visual Studio is not affected.

## If you build a DLL around this library

The old Godot extension handled two things that a new DLL wrapper must handle too. See `extension/` at commit `35eced4`.

- **Late callbacks.** Windows can call back after a capture was stopped. The backend keeps its DLL loaded once it opens a real camera, but not for the test pattern or while listing cameras. The extension kept its DLL loaded from the start, before any thread ran.
- **Slow cleanup.** Destroying a `CaptureService` can wait for Windows. The extension set stopped services aside, waited up to 5 seconds for them on exit, and left any unfinished one alive.

## Tested with

Windows 11, Visual Studio 2026 (MSVC 14.52), Windows SDK 10.0.26100 and CMake 4.5.
