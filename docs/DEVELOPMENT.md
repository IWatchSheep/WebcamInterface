# Development

## How it works

```text
Camera -> Media Foundation or V4L2 -> C++ colour conversion -> newest-frame slot -> runtime -> C interface -> your program
```

| Library | What it holds |
|---|---|
| `webcam_core` | Frames, freshness and the newest-frame slot. Works on any platform |
| `webcam_color` | Capture mode choice and colour conversion. Works on any platform |
| `webcam_camera_backend` | Cameras through Media Foundation or V4L2, the test pattern and `CaptureService` |
| `webcam_capture_runtime` | Joined device list, camera permit, held frames and the cleanup thread |
| `webcam_interface` | The DLL or `.so`: the C interface over everything above |

The viewer in `viewer/` uses only the C interface. See [VIEWER.md](VIEWER.md).

All except `webcam_interface` are always static libraries. Their C++ types must not cross a DLL boundary. Each kind of device is one `ICaptureSource` (`capture_source.hpp`), so a new kind needs no change to the others.

Rules the code follows:

- Camera work runs on its own threads, so the program does not wait for the camera while it runs.
- Only the newest frame is kept. A slow program skips frames and does not build up a queue.
- The camera is asked for its own video format. The project converts the colours itself, so the result is the same on every PC.
- A session counts as stopped only when the system has released the camera. If that takes longer than a second, the status message names the step it is waiting for.
- Only one capture can use cameras at a time. Others are told "busy" at once. The test pattern never needs the permit.
- A listing request is either refused, and then changes nothing, or accepted, and then the new list counts. If the cameras accepted but the test pattern did not, the list is ready without the pattern and its status says why. A ready list with a status is a warning. Only `WC_CATALOG_FAILED` means that nothing could be listed.
- If Windows' media system does not shut down properly, cameras stay blocked until the program restarts.
- Locks are taken in one order: capture, registry, `CaptureService`, session. Nothing waits for a camera or a thread while holding the registry lock.

## Build options

| Option | Default | What it does |
|---|---|---|
| `WEBCAM_BUILD_WINDOWS_BACKEND` | On for Windows | Builds the camera backend. Needs 64-bit Windows. Turn it off to build only the portable parts |
| `WEBCAM_BUILD_LINUX_BACKEND` | On for Linux | The same with V4L2 |
| `WEBCAM_LINUX_MJPEG` | Off | MJPEG cameras on Linux. Needs libjpeg-turbo |
| `WEBCAM_BUILD_VIEWER` | Off | Builds Webcam Viewer. Needs Qt 6 |
| `BUILD_TESTING` | On | Builds the tests |

Everything uses the DLL version of the C++ runtime (`/MD`, or `/MDd` in Debug). Do not mix a Debug build into a Release program.

## Tests

The tests use generated pictures and videos. They never list or open a real camera. Some leave a fake camera stuck on purpose and check that the program still ends. The `PROBE` tests run `capture_probe` itself with fake cameras. Build as described in the [README](../README.md), then run:

```powershell
ctest --test-dir build -C Release -j 3 --output-on-failure
```

In a Debug build, `API.AllocationFailures` and `API.CleanupQueryWithoutMemory` are skipped, because Visual Studio's debug containers cannot survive an injected memory failure.

`PATTERN.StopRace` makes 6000 stops. It takes a few seconds, or much longer on a busy computer.

To check memory use, add these options when configuring. `DLL.ExportsAndDependencies` then fails, because the checker adds its own DLL:

```powershell
"-DCMAKE_CXX_FLAGS=/DWIN32 /D_WINDOWS /EHsc /fsanitize=address /Zi" "-DCMAKE_C_FLAGS=/DWIN32 /D_WINDOWS /fsanitize=address /Zi"
```

To test only the portable parts:

```powershell
cmake -S . -B build-portable -G "Visual Studio 18 2026" -A x64 -DWEBCAM_BUILD_WINDOWS_BACKEND=OFF
cmake --build build-portable --config Release --parallel
ctest --test-dir build-portable -C Release -j 3 --output-on-failure
```

## Linux

`linux_v4l2_backend.cpp` does the work, and every system call goes through `V4l2Api` (`v4l2_api.hpp`), so the `V4L2` tests can replace them. One thread per session waits for a picture or for a wake-up signal, so stopping never waits for the camera. Pictures are copied out before the buffer goes back to the driver. Error codes are negative `errno` values.

Sanitizers, with GCC:

```sh
cmake -S . -B build-asan -DCMAKE_BUILD_TYPE=Release "-DCMAKE_CXX_FLAGS=-fsanitize=address,undefined -g" "-DCMAKE_C_FLAGS=-fsanitize=address,undefined -g"
cmake --build build-asan --parallel
ASAN_OPTIONS=detect_leaks=0 ctest --test-dir build-asan -E "SDK|DLL.Exports" --output-on-failure
```

Leaks are not checked, because some tests leave a capture behind on purpose. The `SDK` and `DLL.Exports` tests expect a normal build. Use `-fsanitize=thread` to look for data races.

To try it without a camera, load the kernel's virtual one with `sudo modprobe vivid n_devs=1`, then run `capture_probe --camera vivid --assume-progressive`. `v4l2-ctl -d /dev/video0 -c disconnect=1` unplugs it.

## The interface

`wc_device.identity` is a SHA-256 hash of the system's device path, so it recognises a camera without revealing the path. `tests/abi_1_0` holds the header of interface 1.0 and a program that uses it. **Never change these files:** they prove that old programs still work. `WebcamInterface_ABI_1_0` beside the project folder holds that program as it was built then. Copy the new DLL to it and run it before each release.

## Make the release files

```powershell
cmake -DBUILD=build -DOUTPUT=out/release -P tools/make_sdk.cmake
```

## How the DLL ends safely

- **Staying loaded.** The first `wc_create` keeps the DLL loaded until the process ends, so a late callback never runs freed code.
- **Giving up a capture.** `wc_try_destroy` and `wc_retire` hand it to a cleanup thread. That thread destroys it once it has finished, and never touches one that has not.
- **Stuck cameras.** If a driver never answers, its capture stays in memory until the process ends. The process can still end at any time.
- **Process-wide data** is built in static storage and never destroyed, because a stuck thread may still use it at exit.

If you use the C++ classes directly, all of this is up to you. Destroying a `CaptureService` waits until the system has released the camera, possibly forever.

## Tested with

Windows 11, Visual Studio 2026 (MSVC 14.52), Windows SDK 10.0.26100 and CMake 4.5. Viewer with Qt 6.12.1.

Ubuntu 26.04.1 in an emulated PC (QEMU), GCC 15.2, Clang 21.1, CMake 4.2, libjpeg-turbo and Qt from Ubuntu.
