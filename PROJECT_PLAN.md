# Project plan: WebcamInterface

**Status:** 2026-12-30. The Author asked Claude to work through all milestones alone, without the approvals and ChatGPT reviews between them. Every part that needs no real camera is written and tested. **No milestone from 2 on is finished before its hardware tests are done.** Nothing is committed or published.

Later on 2026-12-30: ChatGPT reviewed the whole package and approved the architecture. Final hardware tests and the release are not approved. Its eight findings are worked in. The Author saw live video from the real camera in the packaged viewer.

Later on 2026-12-30: H1 to H11 were run on the second PC with Windows 10. ChatGPT reviewed the results: H2 is a real failure (17 handles per camera start) and is being investigated. The 80 % rate limit stays. Work happens on `development/second-pc`.

2026-12-31: The comparison on both PCs showed that keeping only COM started prevents the loss on Windows 10. ChatGPT recommends this simple solution instead of the earlier proposal A1, which also kept Media Foundation started. It is written and tested with fake cameras. **H2 is not passed** until the changed library has run with the real camera.

Later on 2026-12-31: The changed library ran with the real camera on the Windows 10 PC and lost no handles. **The handle loss is resolved for repeated sessions with one capture.** H2 itself stays **not passed**, because the camera sent 15 of 30 frames per second. The limits are unchanged, and no further changes to how COM and Media Foundation are started and ended are planned. What remains is in `docs/RELEASE_CHECKLIST.md`.

Later on 2026-12-31: The Author decided: Windows 11 is the main system, Windows 10 is described as tested on one PC, and Linux stays experimental until it was tested on a real PC with a real camera. A faster webcam will be tested before the stable release, and other work goes on until then. Until the release, a development preview of the SDK serves the Author's own projects.

Later on 2026-12-31: The final tests ran on the Windows 11 PC. **H1 to H11 are passed there,** with 99 % of the offered frame rate in H1, H2 and H7. H3 and H6 passed in a second try, because the camera was neither in use nor blocked in the first. **H13 is fulfilled** with the clarified wording in Milestone 6, which the Author approved: `frame_example` with the camera, `console_example` with the test pattern. H12 is open.

Later on 2026-12-31: The Author decided: a faster webcam is optional for later development and not needed for the Windows 11 release tests. There are no further performance changes before the release. The 4.4 s to the first frame after plugging in are a pass with a limited margin.

Later on 2026-12-31: The short regression ran on the Windows 10 PC with the same files. **H2, H4, H5, H8 and H11 are passed there,** H2 with 97.7 to 99.3 % of the offered rate and no lost handles. ChatGPT confirmed the results. H1 and H7 were not repeated on Windows 10. **H12 is still untested,** and publishing is not decided.

Later on 2026-12-31: ChatGPT approved release candidate 1. The Author decided: its exact files are kept, and there are no more library, performance or limit changes before the release. H12 stays open until there is a physical PC without Visual Studio. Without one, a prerelease that names H12 as untested is prepared. The Linux source stays, but the Linux SDK is not part of the Windows release. See `docs/RELEASING.md`.

Later on 2026-12-31: The Author approved going ahead with the prerelease `v1.0.0-rc.1`, with H12 named as untested. Changes before the stable release would become `rc.2`, `rc.3` and so on, and `v1.0.1` is only for corrections after it. Each push, merge, tag and publication still needs its own permission.

2026-12-29: The eight milestones and decisions D1 to D4 are approved with refinements, which are included here. Milestone 3 does not start before the results of Milestone 2 have been reviewed and approved.

## 1. Direction

WebcamInterface is an independent C++20 webcam library with a plain C interface. This plan takes it from a tested Windows library to a graphical viewer, a reusable SDK, an example in its own repository, and then Linux.

| Topic | Decision |
|---|---|
| Main IDE | CLion, using the same CMake files as the command line |
| First platform | Windows 11, 64-bit. Windows 10 is tested on one PC. Linux with V4L2 comes after the Windows library and the example work |
| Core library | Never depends on Qt, OpenCV, Godot or Unreal Engine |
| Graphical viewer | In this repository, using only the public C interface. Qt 6 Widgets (decision D1) |
| Example | Later, in a separate repository `WebcamInterfaceExample` that uses the finished SDK |
| Other repositories | The original Godot repository stays unchanged. ShimmerVision stays paused |

**Not planned here:** screen capture, sound, recording, streaming, visual effects, face or object recognition, and several cameras at once in one program.

### Rules for every milestone

1. One milestone at a time. The Author approves each one before the next starts.
2. Each milestone ends with a review package for ChatGPT, `CHATGPT_REVIEW.zip`. The previous one is renamed, not overwritten. ChatGPT's advice does not replace the Author's approval.
3. Automatic tests never list or open a real camera.
4. A real camera is started only after the Author has chosen it by name and clearly agreed. Pictures are never saved, sent or inspected by the tools.
5. A test counts as passed only if it was run. Documents keep "tested" and "not tested yet" apart.

## 2. Overview

| # | Milestone | Needs | State |
|---|---|---|---|
| 1 | Review fixes | | Done, not committed yet |
| 2 | Real webcam validation on Windows | 1, permission for each camera test | H1 to H7 passed on Windows 11. On Windows 10, H2 to H6 passed, H1 and H7 narrowly missed the rate limit on 2026-12-30 and were not repeated. See `docs/HARDWARE_TESTS.md` and `docs/RELEASE_CHECKLIST.md` |
| 3 | Viewer: first window with the test pattern | 2 reviewed and approved | Written, automatic tests pass. Display scaling not judged by eye |
| 4 | Viewer: cameras, errors and settings | 3 | Written, automatic tests pass. H8 to H11 passed by hand on Windows 11. On Windows 10, H8, H9 and H11 passed, H10 provisional |
| 5 | SDK 1.0 for Windows | 4 | Written, automatic tests pass. H12 (a PC without Visual Studio) not run, not published |
| 6 | `WebcamInterfaceExample` repository | 5 | Written in a local folder, tests pass, H13 passed. Not on GitHub |
| 7 | Linux: library with V4L2 | 6 | Written, tested with a virtual camera. No real Linux PC yet |
| 8 | Linux: viewer, SDK and example | 7 | Works on Ubuntu 26.04 with X11 in an emulated PC. Wayland and real cameras not tried |

## 3. Milestones

### Milestone 1: Review fixes

Settles the eight findings of ChatGPT's first review and the two of its second one.

**Files**

| Path | Change |
|---|---|
| `tools/probe.hpp`, `tools/probe.cpp`, `tools/capture_probe.cpp` | Testable probe, freshness checks, strict closing, camera chosen by exact name |
| `src/capture_runtime.cpp`, `src/capture_runtime.hpp` | Order of the permit checks, reporting of a missing test pattern |
| `src/capture_api.cpp` | No copy from an empty text |
| `src/webcam_capture_source.cpp`, `src/windows_backend.cpp`, `include/webcam_interface/windows_backend.hpp` | Questions about cleanup and permanent failure need no memory |
| `include/webcam_interface/capture_api.h` | Comments only |
| `tests/capture_probe_tests.cpp`, `tests/check_probe.cmake`, `tests/capture_source_tests.cpp`, `tests/capture_api_tests.cpp`, `tests/capture_test_support.hpp` | New tests |
| `CMakeLists.txt`, `.gitignore`, `README.md`, `docs/DEVELOPMENT.md` | Registration, review packages, test status |

**Acceptance criteria**

- A camera that freezes without an error makes `capture_probe` fail.
- No camera is ever chosen by its place in a list, by a name that two cameras share, or by a name that was shortened.
- A listing request is either refused and changes nothing, or accepted and reported by the new list.
- A list without one kind of device is still usable and carries a warning. Programs can tell it from a complete failure: `WC_CATALOG_READY` with a status, against `WC_CATALOG_FAILED`.
- A permanent camera failure can never be missed, neither when it happens between two checks nor when there is no memory left.

**Automatic tests:** `PROBE.*`, `RUNTIME.PermanentFailureRace`, `RUNTIME.PatternRefusal`, `API.CleanupQueryWithoutMemory`, `DLL.ProbeUnknownOption`, and all earlier tests in Release, Debug, AddressSanitizer and portable builds.

**Manual hardware tests:** none. Listing the cameras is allowed, starting one is not.

### Milestone 2: Real webcam validation on Windows

Proves the library with a real camera before anything is built on it.

**Files**

| Path | Change |
|---|---|
| `docs/HARDWARE_TESTS.md` | Date, camera model, format and result of each test, also of failed ones |
| `tools/probe.*`, `tests/capture_probe_tests.cpp` | `--repeat NUMBER` and `--wait-for-return`, each inside one process, and memory and handle counts |
| `src/webcam_capture_source.cpp` | Only if an unplugged or blocked camera gives an error code that is not recognised yet |
| `tests/capture_source_tests.cpp` | A test for every code that is added |
| `README.md` | Move confirmed points out of "Not checked yet" |

**Acceptance criteria**

- H1 to H7 have a recorded result and meet the limits below. A limit is changed only with the Author's approval and a written reason, never quietly after a failure.
- Losing the camera is reported as `WC_ERROR_SOURCE_LOST`, and a new listing and start then work in the same process.
- With a camera that has an indicator light, the Author sees it go off after every stop. Not applicable to the "USB 2.0 Camera", which has none (Author, 2026-12-30).

**Automatic tests:** the full suite, plus one test for each problem the hardware shows.

**Manual hardware tests:** each needs its own permission from the Author. They print numbers only. This camera needs `--assume-progressive`, see `docs/HARDWARE_TESTS.md`.

| # | Test | Passes when |
|---|---|---|
| H1 | Capture for 3 seconds | `OK`. First frame within 5 s of the start. Measured rate at least 80 % of the offered rate. No gap over 500 ms. Closed within 2 s. Light off within 2 s after that |
| H2 | Start and stop 20 times in one process, 2 seconds each, then once in a new process | 21 of 21 meet the H1 limits. From round 5 to round 20 the process gains at most 10 handles and 5 MB of private memory |
| H3 | Start while another program uses the camera | Within 15 s either frames or an error with a message. Closed within 10 s. After the other program is closed, H1 passes |
| H4 | Unplug during capture, 3 times | Each time `WC_ERROR_SOURCE_LOST` within 5 s of the last frame, and cleanup confirmed within 10 s |
| H5 | After each H4, plug in again, list and start in the same process | Listed within 15 s of plugging in, first frame within 5 s of the start, 3 of 3 times, without a restart |
| H6 | Camera access switched off in Windows privacy settings, then on again | Error with a message within 15 s, no frame, closed within 10 s. After switching on, H1 passes in a new process |
| H7 | 30 minutes without a break | No error, no gap over 1 s, rate at least 80 % of the offered rate. Private memory, averaged over the last 5 minutes, at most 5 MB above the average of minutes 5 to 10. At most 10 more handles |

H4 is timed from the last frame, because the program cannot see the moment of unplugging. H5 is timed from the first notice Windows gives about the returned camera, for the same reason. In H3 and H6, whether the camera works again is judged apart from its frame rate, which belongs to H1 (Author, 2026-12-31). A camera may send fewer pictures in the dark, so H1 and H7 are done in normal room light. These limits are first proposals.

H2, H5 and H7 need the new probe options. These are written and tested with fake cameras first. The viewer is not needed for any of them.

### Milestone 3: Viewer, first window

A small window that shows the test pattern. It never touches a camera, so the drawing and threading can be judged alone.

**Files**

| Path | Contents |
|---|---|
| `CMakeLists.txt` | Option `WEBCAM_BUILD_VIEWER`, off by default, so the library builds without Qt |
| `viewer/CMakeLists.txt` | Finds Qt and builds `webcam_viewer` and its tests |
| `viewer/src/main.cpp` | Program start |
| `viewer/src/main_window.hpp`, `.cpp` | Window, Start and Stop, status line |
| `viewer/src/capture_session.hpp`, `.cpp` | The only file pair that calls the C interface. Has no Qt types |
| `viewer/src/video_widget.hpp`, `.cpp` | Draws the newest frame with the right shape |
| `viewer/tests/capture_session_tests.cpp`, `video_widget_tests.cpp` | Tests |
| `docs/VIEWER.md` | How to install Qt, build and run in CLion |

**Design**

- `capture_session` makes all calls to the C interface on one background worker. The window thread gets finished results as messages and never waits for the library.
- The worker offers only its newest picture, so a slow window skips pictures and does not build up a queue.
- A frame is given back as soon as it is drawn or copied, so the limit of 8 held frames is never reached.
- Stop clears the picture at once. A picture that is out of date is never shown as live.
- Closing the window asks the worker to stop and hides the window at once. The program waits at most 2 seconds in total. After that it calls `wc_retire` or leaves the stuck worker behind, and ends. The window thread never waits without a limit.

**Acceptance criteria**

- The test pattern runs smoothly at its 30 frames per second and keeps its shape at every window size.
- Colours of the eight bars match the known values.
- While a capture starts, stops or hangs, the window thread is never held up for more than 100 ms. A test measures this with a fake camera that hangs.
- After closing the window, the process ends within 3 seconds, also with a stuck camera.
- With `WEBCAM_BUILD_VIEWER=OFF`, nothing looks for Qt. `webcam_interface.dll` never needs a Qt file.

**Automatic tests:** `VIEWER.PatternFrames`, `VIEWER.StopClearsPicture`, `VIEWER.AspectRatio`, `VIEWER.Colours`, `VIEWER.FramesAreReleased`, `VIEWER.StaysResponsive` and `VIEWER.CloseWhileStuck` (fake camera that hangs), `DLL.ExportsAndDependencies` (no Qt). They run without a visible window, using Qt's offscreen mode.

**Manual hardware tests:** none with a camera. By eye: 100 % and 150 % display scaling, and moving the window between two screens if there are two.

### Milestone 4: Viewer, cameras, errors and settings

**Files**

| Path | Contents |
|---|---|
| `viewer/src/device_list.hpp`, `.cpp` | Camera list, refresh, keeping the choice |
| `viewer/src/options_panel.hpp`, `.cpp` | Colour matrix, colour range, "treat as progressive" |
| `viewer/src/capture_session.*`, `main_window.*` | Errors, lost camera, frame rate and age |
| `include/webcam_interface/capture_api.h`, `src/capture_api.cpp`, `src/capture_runtime.*`, `src/windows_backend.cpp` | Camera identity (decision D2) |
| `tests/capture_api_tests.cpp`, `tests/capture_api_layout.h` | Tests for the addition |
| `tests/abi_1_0/capture_api.h`, `tests/abi_1_0/old_client.c` | Exact copy of the last 1.0 header, and a C program that includes only this copy |
| `viewer/tests/device_list_tests.cpp` | Tests |

**Acceptance criteria**

- Starting the viewer or refreshing the list turns no camera on. Only the Start button does.
- After a refresh the earlier choice stays only if it is certainly the same camera, also when two cameras have the same name.
- A lost, busy or blocked camera gives a message a non-programmer understands, and says what to do.
- The viewer never saves or sends a picture and does not use the network.
- Programs built for version 1.0 of the C interface still work with the new DLL, without building them again.
- A partial device list shows the usable devices and a warning. A complete failure shows an error and an empty list.

**Automatic tests:** `VIEWER.NoCameraWithoutStart`, `VIEWER.KeepsChoice`, `VIEWER.DuplicateNames`, `VIEWER.LostCamera`, `VIEWER.BusyCamera`, `VIEWER.Options`, `VIEWER.PartialList`, `API.OldStructSizes`, `API.DeviceIdentity`, `DLL.OldClient`.

`DLL.OldClient` is a program compiled with the unchanged 1.0 header and import library, run with the new DLL. It puts guard bytes behind every struct, so a DLL that writes the larger 1.1 struct is caught. The 1.0 header is copied before the first change to the interface. One program built then is also kept outside the repository with its SHA-256, and run once by hand for each release.

**Manual hardware tests**

| # | Test | Expected |
|---|---|---|
| H8 | Choose the camera and press Start and Stop ten times | Picture and light follow each time |
| H9 | Unplug, plug in, refresh, start | Clear message, then works |
| H10 | Judge skin, white, black and movement by eye | Natural, or solved with a setting |
| H11 | Close the window while the camera runs | Light goes off and the program ends |

### Milestone 5: SDK 1.0 for Windows

**Files**

| Path | Contents |
|---|---|
| `CMakeLists.txt`, `cmake/WebcamInterfaceConfig.cmake.in` | `find_package(WebcamInterface)` with the target `WebcamInterface::webcam_interface` |
| `CMakePresets.json` | The same Debug, Release and SDK builds in CLion and on the command line |
| `tests/sdk_consumer/CMakeLists.txt`, `main.c`, `main.cpp` | A tiny project that knows only the installed files |
| `tools/make_sdk.cmake` | Makes the ZIP and its SHA-256 file |
| `docs/SDK.md`, `CHANGELOG.md` | Use, promises about compatibility, changes |

**Acceptance criteria**

- The ZIP holds `bin`, `lib`, `include`, `cmake`, the licence and the SDK guide, and contains no private path.
- A project in another folder builds and runs with `find_package` alone, in C and in C++, also after the SDK folder has been moved.
- The interface is frozen: later 1.x versions keep every function and struct size.
- The viewer is a separate ZIP with its Qt files and licence texts.

**Automatic tests:** `SDK.Consumer`, `SDK.ConsumerAfterMove`, `SDK.Contents`, `DLL.ExportsAndDependencies`.

**Second PC:** the Author has a second physical PC for independent tests. Part A of `testkit/TESTING_GUIDE.md` is done there before Visual Studio, CLion or Qt is installed. `tools/make_testkit.cmake` collects the kit. The main PC stays the development machine. Windows Sandbox, Hyper-V and other changes to its virtualization, boot or power settings are not allowed, because they broke its sleep function before.

**Manual hardware tests:** H12, the SDK's `capture_probe` and the viewer ZIP on a Windows PC or account without Visual Studio, first with the test pattern and then with a camera.

Publishing a release needs its own permission from the Author.

### Milestone 6: WebcamInterfaceExample

A separate repository that shows how another program uses the SDK. Creating it on GitHub needs the Author's permission.

**Files, in the new repository**

| Path | Contents |
|---|---|
| `CMakeLists.txt`, `CMakePresets.json` | Uses `find_package(WebcamInterface 1.0)` |
| `src/console_example.c` | Smallest useful program in C |
| `src/frame_example.cpp` | C++ with automatic clean-up, reads pixels in memory only |
| `tests/CMakeLists.txt` | Runs both with the test pattern |
| `README.md`, `LICENSE` | From the SDK ZIP to a running program |

**Acceptance criteria**

- It contains no source file of the library, and no path to this repository.
- Someone who follows only its README gets a running program.
- Every problem met on the way is fixed in the SDK, not worked around in the example.

**Automatic tests:** `EXAMPLE.Console`, `EXAMPLE.Frame`, each with the test pattern and a time limit.

**Manual hardware tests:** H13:

- `console_example`: successfully capture frames from the built-in test pattern.
- `frame_example`: successfully capture frames from a physical webcam.

This is a clarification that the Author explicitly approved on 2026-12-31. The original wording was "H13, both examples with a real camera chosen by name". `console_example` never uses a camera, by design, and the examples stay simple.

### Milestone 7: Linux library with V4L2

**Files**

| Path | Contents |
|---|---|
| `src/linux_v4l2_backend.cpp`, `src/v4l2_api.hpp` | Listing, formats, streaming and stopping |
| `src/v4l2_format.hpp`, `.cpp` | V4L2 formats to this library's formats |
| `src/capture_service.cpp`, `include/webcam_interface/capture_service.hpp` | Shared session code, moved out of `windows_backend.*` |
| `src/module_lifetime_linux.cpp`, `include/webcam_interface/export.h` | Keeping the library loaded, visible functions |
| `CMakeLists.txt` | Option `WEBCAM_BUILD_LINUX_BACKEND` |
| `tests/v4l2_adapter_tests.cpp`, `tests/check_so.cmake` | Fake V4L2 calls, exported functions |
| `docs/DEVELOPMENT.md` | Linux build and design |

The move of the shared session code comes first, as its own step without any change in behaviour. The Windows tests must give the same results before and after it.

**Acceptance criteria**

- The same `capture_api.h` works on both systems, and the same runtime and C interface tests pass.
- YUY2 and NV12 work without extra libraries. MJPEG needs a decoder, see decision D3.
- Unplugging gives `WC_ERROR_SOURCE_LOST`, and stopping never hangs the program.
- The Windows version has no new dependency and no changed behaviour.

**Automatic tests:** `V4L2.*` with fake calls, the shared tests on Linux with GCC and Clang, AddressSanitizer and UndefinedBehaviorSanitizer. The latter also covers the `memcpy` finding of Milestone 1, which Visual Studio cannot check.

**Manual hardware tests:** H1 to H5 and H7 on a real Linux PC. H6 becomes "no permission for `/dev/video*`". A virtual machine counts only as an early check.

### Milestone 8: Linux viewer, SDK and example

**Files:** `viewer/CMakeLists.txt`, `tools/make_sdk.cmake`, `cmake/WebcamInterfaceConfig.cmake.in`, `docs/SDK.md`, `docs/VIEWER.md`, and the README and CMake files of the example repository.

**Acceptance criteria:** the viewer, the SDK and the example work on one named Linux version with the same source code, on Wayland and on X11.

**Automatic tests:** all `VIEWER`, `SDK` and `EXAMPLE` tests on both systems.

**Manual hardware tests:** H8 to H13 on Linux.

## 4. Decisions for the Author

| # | Question | Proposal | Needed before |
|---|---|---|---|
| D1 | Library for the window, **approved** | **Qt 6 Widgets, 6.12 LTS**, as separate DLLs under the LGPL. It has buttons, lists and Linux support ready, and a widget can draw a memory picture directly. Cost: a large install, and the viewer download must carry Qt's DLLs and licence texts. Alternative: Dear ImGui with SDL, which is smaller but looks less like a normal Windows program | Milestone 3 |
| D2 | **Approved.** How to recognise the same camera again | Add an opaque identity to the end of `wc_device` as version 1.1. It would be made from Windows' device path, without revealing that path. It may change when the camera is plugged into another port | Milestone 4 |
| D3 | **Approved.** MJPEG on Linux | libjpeg-turbo, only in the Linux backend and only when switched on | Milestone 7 |
| D4 | **Approved.** Which Linux version to support first | The current Ubuntu LTS version | Milestone 7 |

**Before Qt is installed**, these points are checked in Qt's own documents, recorded in `docs/VIEWER.md`, and shown to the Author:

1. The exact supported 6.12 version, and that its Windows 11 list names Visual Studio 2026.
2. The licence of Qt Core, Gui and Widgets and of the plugins the viewer ships.
3. What the LGPL asks of the viewer ZIP: licence texts, a notice, access to Qt's source, and Qt DLLs that the user can replace.

If one of them does not fit, D1 is decided again. The library itself stays in the public domain and never needs Qt.

## 5. Risks

| Risk | What we do |
|---|---|
| Only one USB camera is available for tests | The README names what was tested. Other formats are tested with files and fake cameras |
| Unknown error codes for lost or blocked cameras | Milestone 2 records the real codes before the viewer depends on them |
| A driver that never answers | Already isolated: the capture is given up and the program can still end. Fake-camera tests keep checking it |
| The interface needs a change after programs use it | It is frozen only in Milestone 5, after the viewer has used it. Additions go to the end of structs |
| Moving shared code for Linux breaks Windows | A separate step with the same tests before and after |
| Tests that depend on time fail on a busy computer | Time limits belong to each step, and evidence names the load when it matters |
