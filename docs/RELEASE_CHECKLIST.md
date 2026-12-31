# Remaining work for the first stable release

State: 2026-12-31. Covers version 1.0.0 for Windows. H1 to H13 are the hardware tests in the [project plan](../PROJECT_PLAN.md), with results in [HARDWARE_TESTS.md](HARDWARE_TESTS.md). Each camera test needs the Author's permission.

**Decided by the Author on 2026-12-31:** Windows 11 is the main system. Windows 10 is described as tested on one PC. Linux stays experimental. A faster webcam is tested before the stable release, but other work does not wait for it. All limits stay.

## 1. Library defects

**No defect is confirmed in the library. One result is unexplained: H6 on Windows 11.**

- [x] 17 handles lost at each camera start on Windows 10: **resolved for repeated sessions with one capture**, confirmed with the camera.
- [x] H5 was measured from the probe's own request. It now begins with Windows' first notice about exactly this camera. Confirmed with the camera on Windows 11, three times.
- [ ] H6 on Windows 11 delivered frames although the camera should have been blocked. Probably the switch was not off, but **until H6 is repeated, a defect is not ruled out.**
- [ ] Documented limit, not planned to change: a program that creates a **new** capture for each session on Windows 10 should still lose handles, because Windows itself loses them. This case has not been measured.

## 2. Hardware limitations

None of these can be solved by changing the library.

| Limitation | Effect |
|---|---|
| The Blackweb camera does not always send the 30 pictures per second it offers. On Windows 11 it sent 29.9 on 2026-12-31, but 15 before that. On Windows 10 it sent 15 to 24. A tool without this library measured 15 and 24 too. The reason is not known, perhaps light | **H1, H2 and H7 are passed on Windows 11 and not on Windows 10.** The limit stays at 80 % |
| It marks normal video as interlaced | Needs `assume_progressive` |
| It has no indicator light | Light tests do not apply |

- [x] Run H1, H2 and H7 with a camera that really reaches 80 % of its offered rate. The Blackweb camera did so on Windows 11.
- [ ] The faster webcam that the Author wants to test before the stable release. It is no longer needed to pass H1, H2 and H7 on Windows 11, but would be the second camera model. The Author decides.

## 3. Final hardware tests

`FINAL_TESTS.cmd` in the new test kit guides through them. All with the current packages, because the earlier runs used older ones.

**Windows 11, the main system: the full plan**

Run on 2026-12-31, see [HARDWARE_TESTS.md](HARDWARE_TESTS.md#final-tests-on-windows-11).

| | Test | Result |
|---|---|---|
| [x] | **H1, H2, H7** | Passed, with 99.2 to 99.8 % of the offered rate |
| [ ] | **H3**, camera in use by another program, then **H3Recovery** | **Repeat.** Frames came, but it is not proven that the other program was using the camera |
| [x] | **H4 and H5**, three times unplugged and plugged in again | Passed. The first frame after plugging in took 4.4 s, limit 5 s |
| [ ] | **H6**, camera blocked in Windows' privacy settings, then **H6Recovery** | **Not passed, repeat.** Frames came. Probably access was not switched off |
| [x] | **H8, H9, H11** with the new viewer package | Passed, by hand |
| [x] | **H10**, colours and movement | Passed, by eye |
| [ ] | **H13**, both example programs with a camera | Not run |
| [ ] | **H12**, on a PC without Visual Studio | Both present PCs have it, so another physical PC is needed. No virtual machine or Windows Sandbox |

To repeat only the open ones: `FINAL_TESTS.cmd -Only H3,H3Recovery,H6,H6Recovery`. For H3, look at the picture in the Camera app before typing YES. For H6, check that the Camera setting for desktop apps really shows *Off*.

**Windows 10: a short regression only,** because the same library was already measured there

| | Test | Why |
|---|---|---|
| [ ] | **H2** | Handles, the one thing where Windows 10 behaves differently |
| [ ] | **H4 with H5**, once | The new timing with the notices of Windows 10 |
| [ ] | **H8 and H11** | The new viewer package |

**Useful, or name them as untested in the release:** a camera that sends NV12, MJPEG or RGB32, two cameras at once, the viewer at 150 % display scaling and on two screens.

**Linux** leaves the experimental state only after H1 to H7 on a real Linux PC with a real camera, and the viewer on Wayland.

## 4. Preparing the release

- [x] SDK, viewer and test kit made again with the handle fix. They hold exactly the library that was tested with the camera.
- [x] SDK and `WebcamInterfaceExample` tested with the new packages, with the test pattern.
- [x] Linux SDK made again as an experimental version. All tests pass in an emulated PC with fake cameras.
- [x] Dependencies, checksums, licence texts, notice and Qt source checked with `tools/check_packages.ps1`.
- [x] Development preview of the SDK for the Author's own projects, made from a committed state.
- [ ] Run all automatic tests on the final commit, and the old 1.0 program with the final DLL.
- [ ] Offer the Qt source archive beside the viewer ZIP, in the same release.
- [ ] Push, merge, tag and publish, each only with the Author's permission.
