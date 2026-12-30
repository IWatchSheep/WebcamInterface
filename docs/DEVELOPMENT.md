# Development

## How it works

```text
Camera -> Media Foundation -> C++ colour conversion -> newest-frame slot -> runtime -> C interface -> your program
```

| Library | What it holds |
|---|---|
| `webcam_core` | Frames, freshness and the newest-frame slot. Works on any platform |
| `webcam_color` | Capture mode choice and colour conversion. Works on any platform |
| `webcam_windows_backend` | Cameras through Media Foundation, the test pattern and `CaptureService` |
| `webcam_capture_runtime` | Joined device list, camera permit, held frames and the cleanup thread |
| `webcam_interface` | The DLL: the C interface over everything above |

All except `webcam_interface` are always static libraries. Their C++ types must not cross a DLL boundary. Each kind of device is one `ICaptureSource` (`capture_source.hpp`), so a new kind needs no change to the others.

Rules the code follows:

- Camera work runs on its own threads, so the program does not wait for the camera while it runs.
- Only the newest frame is kept. A slow program skips frames and does not build up a queue.
- Windows is asked for the camera's own video format. The project converts the colours itself, so the result is the same on every PC.
- A session counts as stopped only when Windows has released the camera. If that takes longer than a second, the status message names the step it is waiting for.
- Only one capture can use cameras at a time. Others are told "busy" at once. The test pattern never needs the permit.
- A listing request is either refused, and then changes nothing, or accepted, and then the new list counts. If the cameras accepted but the test pattern did not, the list is ready without the pattern and its status says why. A ready list with a status is a warning. Only `WC_CATALOG_FAILED` means that nothing could be listed.
- If Windows' media system does not shut down properly, cameras stay blocked until the program restarts.
- Locks are taken in one order: capture, registry, `CaptureService`, session. Nothing waits for a camera or a thread while holding the registry lock.

## Build options

| Option | Default | What it does |
|---|---|---|
| `WEBCAM_BUILD_WINDOWS_BACKEND` | On for Windows | Builds the camera backend. Needs 64-bit Windows. Turn it off to build only the portable parts |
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

Known issue with other compilers: an optimised GCC build reports `-Wmismatched-new-delete` in `tests/yuv_convert_tests.cpp`, where the tests replace `new` and `delete` on purpose. Warnings count as errors, so that test does not build there without allowing this one warning. Visual Studio is not affected.

## How the DLL ends safely

- **Staying loaded.** The first `wc_create` keeps the DLL loaded until the process ends, so a late Windows callback never runs freed code.
- **Giving up a capture.** `wc_try_destroy` and `wc_retire` hand it to a cleanup thread. That thread destroys it once it has finished, and never touches one that has not.
- **Stuck cameras.** If a driver never answers, its capture stays in memory until the process ends. The process can still end at any time.
- **Process-wide data** is built in static storage and never destroyed, because a stuck thread may still use it at exit.

If you use the C++ classes directly, all of this is up to you. Destroying a `CaptureService` waits until Windows has released the camera, possibly forever.

## Tested with

Windows 11, Visual Studio 2026 (MSVC 14.52), Windows SDK 10.0.26100 and CMake 4.5.
