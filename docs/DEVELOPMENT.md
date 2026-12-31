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
- COM stays started on Windows from a capture's first camera start until the capture is given up. See [Keeping COM started](#keeping-com-started).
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

The test programs then need `clang_rt.asan_dynamic-x86_64.dll`. Outside a Developer PowerShell, Windows cannot find it and shows a "System Error" box for each test. Put the compiler's folder in front of the search path for that window only, with the version you have:

```powershell
$env:PATH = "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Tools\MSVC\14.52.37025\bin\Hostx64\x64;$env:PATH"
ctest --test-dir build-asan -C Release -j 3 --output-on-failure
```

This file belongs to the compiler and is never part of the SDK or the viewer: `DLL.ExportsAndDependencies` refuses it in a normal build.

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

Leaks are not checked, because some tests leave a capture behind on purpose. The `SDK` and `DLL.Exports` tests expect a normal build. Use `-fsanitize=thread` to look for data races, with `TSAN_OPTIONS=report_thread_leaks=0` for the same reason.

The viewer needs care with `-fsanitize=thread`, because Qt from Ubuntu is not built for it. A program with one Qt button or list and nothing of this project already crashes there, so set `QT_STYLE_OVERRIDE=windows`. Qt's own threads are then reported as races. A suppression file with `called_from_lib:libQt6Core.so` (the same for `Gui` and `Widgets`) and `thread:libQt6Core.so` hides these and keeps the ones in this project visible. Tests that need 30 pictures per second fail when the computer is too slow for the sanitizer.

`DLL.LoadAndUnload` replaces `dlopen` to prove that nothing starts when the library cannot be kept loaded.

To try it without a camera, load the kernel's virtual one with `sudo modprobe vivid n_devs=1`, then run `capture_probe --camera vivid --assume-progressive`. `v4l2-ctl -d /dev/video0 -c disconnect=1` unplugs it.

## Finding lost handles

`lifecycle_check` (Windows only, a diagnostic, not in the SDK) repeats one part of a capture's life and counts the process's handles by type, its threads and its memory after every round. It reads only its own process, so it needs no administrator rights. It was written for test H2, where each new start of a camera kept 17 handles. A count Windows could not give is shown as `?`, never as 0, and types that do not add up to the total make the result `UNCERTAIN` (exit code 3).

**Closed and freed are two moments.** `wc_try_destroy` proves that the session is over and the camera free. The library ends COM and frees the capture a moment later on its own threads, and only then does `wc_retired_count()` go back to 0. `lifecycle_check` and `capture_probe` print both moments and wait up to 10 seconds for the second one before they measure "after closing". If it does not come, they report `CLEANUP NOT CONFIRMED` and fail. The limits for closing in the hardware tests are about the first moment, `Session closed after`.

| Mode | What repeats | Camera |
|---|---|---|
| `pattern` | The library with the test pattern: start, frames, stop, confirmed cleanup | None |
| `com-mf` | COM and Media Foundation started and shut down | None |
| `list`, `library-list` | Listing the cameras, with plain Media Foundation or with the library | Listed, not turned on |
| `open`, `sync`, `async` | Plain Media Foundation, without this library: open and close the camera; read synchronously; read asynchronously as the library does | **Turned on** |
| `library` | The library, like `capture_probe --repeat` | **Turned on** |

Camera modes need `--camera "NAME"` with the exact name. The plain ones also need the mode, `--format YUY2 --width 640 --height 480 --fps 30` for example: use the one the library chose, which `capture_probe` prints as `Source:`. They set it as the library does (`SetNativeMediaType`, then only the output format) and print what was negotiated, including whether the video is progressive. `--persistent-mf` keeps COM and Media Foundation started for the whole run. `--persistent-com` keeps only COM started, to tell the two apart. `--from` and `--max-growth` judge the growth after the first rounds.

**Safety.** Run camera modes only through `tools/lifecycle_series.ps1`, which starts each run in a new process with a time limit, because a driver may block any call. A failed round ends the run, and a failed run ends the series. If a flush, the release of the callback or the shutdown of the source cannot be confirmed, the objects that may still be in use are kept on purpose and COM and Media Foundation stay started. Camera series need `-CameraPermission`.

```powershell
tools\lifecycle_series.ps1 -Series NoCamera
tools\lifecycle_series.ps1 -Series Pilot -CameraPermission   # Only after the Author agreed
tools\lifecycle_series.ps1 -Series Compare -CameraPermission # Short comparison of two computers, also only then
```

**On a PC without the project.** `testkit/h2_compare/make_kit.ps1 -Output FOLDER` collects the Release program, its DLL, the C++ runtime and scripts for the `Compare` series. It needs only Windows PowerShell 5.1 there, and asks before it turns the camera on. Its summary says `COMPLETE` only if all eight runs hold valid measurements. More handles than the H2 limit allows are a valid measurement. After that, `h2_test.ps1` runs the formal test H2 with `capture_probe`, with its own permission, and judges handles and frame rate separately. `h2_test.ps1 -Folder FOLDER -Program capture_probe.exe -Pattern` tries it without a camera.

**`async` compared with the library.** The same: one read at a time, issued and awaited by the thread that owns the reader, the same reader settings, frame memory locked and unlocked, then `Flush`, waiting for `OnFlush` and for running callbacks, releasing the reader and the callback, waiting until the callback object is gone, and only then `IMFMediaSource::Shutdown`. Different: frames are not converted to RGBA, the buffer is always locked with `Lock`, while the library uses `Lock2DSize` when the buffer offers it, no freshness or format-change handling, and there is no `CaptureService`, catalogue or C interface around it. A difference in handles between `async` and `library` points to those parts.

`TOOL.LifecyclePattern` and `MF.RepeatedSessionsKeepHandles` repeat the check without a camera in the normal tests. `LASTING`, `MF.LastingCom` and `RUNTIME.StuckGivingBack` check that COM is kept and given back properly.

[Sysinternals Handle](https://learn.microsoft.com/sysinternals/downloads/handle) (`handle64 -s -p PID`) gives a second opinion from outside the process. Without administrator rights it cannot name all types.

## Timing a returned camera

Test H5 allows 15 seconds from plugging a camera in until the library lists it. `capture_probe --wait-for-return` gets the start of that time from Windows (`CM_Register_Notification` in `tools/device_watch.cpp`) and not from the library or from its own request.

- It watches cameras (`KSCATEGORY_VIDEO_CAMERA`, `KSCATEGORY_VIDEO`) and USB devices, and begins before the camera is turned on. If Windows refuses, the camera stays off.
- **Which camera.** While it is still connected, the probe looks for the one camera whose Windows name gives the same `wc_device.identity` that the library reports. It notes all names of that camera and of the USB device it belongs to. Only notices with exactly these names count. Other devices never do, not even the same model in another port.
- The time begins with the first notice about the camera or its USB device. If they came more than once, because of a loose plug, the first return counts, so the time can only be too long.
- The probe judges the limit itself. It prints `MEASUREMENT UNCERTAIN` with the reason, and fails, if the camera cannot be told apart, if its notices are missing or incomplete, or if a loose plug makes the time exceed the limit. Whether the camera works again is still tested and printed.

**How uncertain the time is**

| Part | Effect |
|---|---|
| From the plug touching the port to Windows' first notice: detecting, resetting and reading the device, and loading its driver, which takes longer the first time | Not included, and not visible to a program. The time looks **shorter** than it is |
| Delivery of the notice to the probe | The time looks slightly shorter |
| The list is asked for again every 0.1 s, and one listing takes a moment itself | The time looks **longer** than it is |

The time since the probe's request is printed as well. It includes the person, so if it is under 15 seconds, the limit is met whatever the uncertainty is, unless the camera was plugged in before the request.

Checked so far: the evaluation with made-up notices, also in the middle of notices about other devices (`PROBE.LateReturn`, `UnnoticedReturn`, `ReturnWithoutWatch`, `FindReturn`, `UnrelatedDevices`, `UnrelatedDevicesLate`, `OnlyUnrelatedDevices`, `UnclearCamera`), and that watching begins and ends without losing handles (`TOOL.DeviceWatch`). On the Windows 11 PC, the connected camera was found by its identity, with two camera names and its USB device, while it stayed off. In the final tests on 2026-12-31 it was unplugged three times: all notices were matched, and the camera was listed 1120 to 1147 ms after the first one. On the Windows 10 PC it was unplugged once, with 1080 ms. **A real notice needs a camera that is really unplugged and has not been seen yet.** On Linux the time is not measured.

## Keeping COM started

On Windows 10, every camera session costs 17 handles if nothing keeps COM started between sessions, with or without this library (test H2 in [HARDWARE_TESTS.md](HARDWARE_TESTS.md)). Keeping COM started prevents this. Media Foundation does not have to stay started. Confirmed with the real camera on 2026-12-31: the library alone loses no handles over 20 sessions, while plain Media Foundation still loses 17 for each.

- **Who.** The reaper thread of each `CaptureService`, which lives as long as the service and does nothing else with COM. It calls `CoInitializeEx` before the first camera session, and `CoUninitialize` once, on the same thread, after its last session. `S_FALSE` is balanced like `S_OK`.
- **When not.** Listing and the test pattern never start it.
- **Sessions are unchanged.** The owner thread still calls `CoInitializeEx`, `MFStartup`, `MFShutdown` and `CoUninitialize` for itself.
- **If it fails,** nothing is left to undo. That start ends with the error, and the next one tries again.
- **Stuck sessions.** If a session's cleanup is not proven, the reaper never gets to `CoUninitialize`, so COM stays under everything still in use.
- **If `CoUninitialize` hangs,** only that capture stays behind. The cleanup thread asks `ICaptureSource::close()` again and again and never waits. The capture stays in `wc_retired_count()` and keeps one of the 16 places. Its camera is already closed and free for other captures. The process can end at any time.

The platform decides what is kept: `BackendPlatform::prepare_thread` returns a `ThreadRuntime`, or nothing, as on Linux.

**What this means for programs.** Use one capture for repeated camera sessions, as the viewer and `capture_probe` do. On Windows 10, a new capture for every session should still cost the handles (not measured), unless the program or another capture keeps COM started. While any thread keeps COM started this way, threads of the program that never started COM count as part of the multithreaded apartment. Before, that was so only during a session. A thread can still choose its own kind with `CoInitializeEx`.

This replaces an earlier proposal ("A1") that also kept Media Foundation started. It was never built.

## The interface

`wc_device.identity` recognises a camera again, and `identity_kind` says how far to trust it:

| Kind | Windows | Linux |
|---|---|---|
| `WC_IDENTITY_DEVICE` | The device path holds the camera's own serial number | USB maker, model and serial number |
| `WC_IDENTITY_PLACE` | Any other device path, which Windows makes up from the model and the port. Most webcams | Port, driver, name and model. Also when two cameras in the list have the same serial number |
| `WC_IDENTITY_UNKNOWN` | Never | The driver names no port |

The name of a device file, such as `/dev/video0`, is never part of it. Identities are hashes, so they reveal none of this. **No identity is proof:** some makers give every camera the same serial number.

A selection is stricter. On Linux it remembers the device file itself, and the start is refused with `WC_ERROR_STALE_SELECTION` when the camera was plugged in again or replaced after the list was made. The check uses the file that is already open, so nothing can change after it. On Windows the start uses the full device path, and there is no such check for the same model in the same port.

`tests/abi_1_0` holds the header of interface 1.0 and a program that uses it. **Never change these files:** they prove that old programs still work. `WebcamInterface_ABI_1_0` beside the project folder holds that program as it was built then. Copy the new DLL to it and run it before each release.

## Make the release files

```powershell
cmake -DBUILD=build -DOUTPUT=out/release -P tools/make_sdk.cmake
cmake -DBUILD=build -DOUTPUT=out/release -P tools/make_testkit.cmake
```

The second command collects the kit for tests on another PC from the finished ZIPs. Its texts and scripts are in `testkit`.

**Development preview of the SDK,** for the Author's own projects before the release. It is refused if anything is not committed. Build after the commit. `PREVIEW.txt` names the commit and the library's SHA-256. Use a new number each time:

```powershell
cmake -DBUILD=build -DOUTPUT=out/preview -DPREVIEW=2 -P tools/make_sdk.cmake
```

**Check all packages.** This compares checksums, the library in every package, what each program needs, licence texts, the Qt files and the Qt source:

```powershell
pwsh -NoProfile -File tools/check_packages.ps1 -Qt C:/Qt/6.12.1/msvc2022_64
```

If the library's code did not change, build in the same folder as before. The library is then not linked again and stays exactly the file that was tested with the camera. `-Library SHA256` checks that.

## Moving work to another PC

Work travels as a folder with Git bundles in `git`, each with a `.refs.txt` list (`git for-each-ref --format='%(objectname) %(refname)'`), and `SHA256SUMS.txt` over all files. Copy `tools/verify_transfer.ps1` into the folder before making the checksums. It needs no repository: each bundle is unpacked and checked in a temporary one. Plain `git bundle verify` needs a repository and does not notice damaged contents.

```powershell
pwsh -NoProfile -File .\verify_transfer.ps1
```

## How the DLL ends safely

- **Staying loaded.** The first `wc_create` keeps the DLL loaded until the process ends, so a late callback never runs freed code.
- **Giving up a capture.** `wc_try_destroy` and `wc_retire` hand it to a cleanup thread. Once the capture has finished, that thread asks it to close, and destroys it when it has. It never waits for one, and never touches one that has not finished.
- **Stuck cameras.** If a driver never answers, its capture stays in memory until the process ends. The process can still end at any time.
- **Process-wide data** is built in static storage and never destroyed, because a stuck thread may still use it at exit.

If you use the C++ classes directly, all of this is up to you. Destroying a `CaptureService` waits until the system has released the camera and COM has closed, possibly forever. Call `close()` until it returns true to avoid the wait.

## Tested with

Windows 11, Visual Studio 2026 (MSVC 14.52), Windows SDK 10.0.26100 and CMake 4.5. Viewer with Qt 6.12.1.

Windows 10 Pro 22H2 on a second PC: the same Visual Studio, SDK and CMake. Library, SDK and example built and tested there on 2026-12-30. The viewer from the package, not built there yet.

Ubuntu 26.04.1 in an emulated PC (QEMU), GCC 15.2, Clang 21.1, CMake 4.2, libjpeg-turbo and Qt from Ubuntu.
