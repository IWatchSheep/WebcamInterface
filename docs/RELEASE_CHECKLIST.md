# Remaining work for the first stable release

State: 2026-12-31. Covers version 1.0.0 for Windows. H1 to H13 are the hardware tests in the [project plan](../PROJECT_PLAN.md), with results in [HARDWARE_TESTS.md](HARDWARE_TESTS.md). Each camera test needs the Author's permission.

**Decided by the Author on 2026-12-31:** Windows 11 is the main system. Windows 10 is described as tested on one PC. Linux stays experimental. A faster webcam is optional, for later development, and not needed for the Windows 11 release tests. No further library or performance changes are made before the release. All limits stay.

**Release candidate 1 is approved** by ChatGPT, and the Author keeps its exact files. **H12 stays open** until it can be done on a physical PC without Visual Studio. Until then, the Author approved going ahead with the prerelease `v1.0.0-rc.1`, which names H12 as untested. Changes before the stable release would become `rc.2`, `rc.3` and so on. `v1.0.1` is only for corrections after the stable `v1.0.0`. The Linux source stays in the project, but the Linux SDK is not part of the Windows release. How to publish is in [RELEASING.md](RELEASING.md).

## 1. Library defects

**No open defect is known in the library.**

- [x] 17 handles lost at each camera start on Windows 10: **resolved for repeated sessions with one capture**, confirmed with the camera.
- [x] H5 was measured from the probe's own request. It now begins with Windows' first notice about exactly this camera. Confirmed with the camera on Windows 11, three times.
- [x] The first try of H6 on Windows 11 delivered frames. The privacy switch had not been moved. The repetition passed.
- [ ] Documented limit, not planned to change: a program that creates a **new** capture for each session on Windows 10 should still lose handles, because Windows itself loses them. This case has not been measured.

## 2. Hardware limitations

None of these can be solved by changing the library.

| Limitation | Effect |
|---|---|
| The Blackweb camera does not always send the 30 pictures per second it offers. On Windows 11 it sent 29.9 in its usual place and 15 towards a dimly lit part of the room. On Windows 10 it sent 15 to 24, and 29.3 to 29.8 in the last run. A tool without this library measured 15 and 24 too. The light is the likely reason | **H1, H2 and H7 are passed on Windows 11.** On Windows 10, H2 is passed. H1 and H7 were last run there before that and narrowly missed the rate. The limit stays at 80 % |
| It marks normal video as interlaced | Needs `assume_progressive` |
| It has no indicator light | Light tests do not apply |

- [x] Run H1, H2 and H7 with a camera that really reaches 80 % of its offered rate. The Blackweb camera did so on Windows 11.
- Optional, after the release: a faster webcam. It would also be the second camera model.

## 3. Final hardware tests

`FINAL_TESTS.cmd` in the new test kit guides through them. All with the current packages, because the earlier runs used older ones.

**Windows 11, the main system: the full plan**

Run on 2026-12-31, see [HARDWARE_TESTS.md](HARDWARE_TESTS.md#final-tests-on-windows-11).

| | Test | Result |
|---|---|---|
| [x] | **H1, H2, H7** | Passed, with 99.2 to 99.8 % of the offered rate |
| [x] | **H3**, camera in use by another program, then **H3Recovery** | Passed in the second try: a clear error within 112 ms, then it worked again |
| [x] | **H4 and H5**, three times unplugged and plugged in again | Passed, **with a limited margin:** the first frame after plugging in took 4.4 s all three times, limit 5 s. Accepted by the Author, no change before the release |
| [x] | **H6**, camera blocked in Windows' privacy settings, then **H6Recovery** | Passed in the second try: a clear error within 171 ms and no frame, then it worked again |
| [x] | **H8, H9, H11** with the new viewer package | Passed, by hand |
| [x] | **H10**, colours and movement | Passed, by eye |
| [x] | **H13**, `console_example` with the test pattern and `frame_example` with a physical webcam | Passed. The wording was clarified with the Author's explicit approval |
| [ ] | **H12**, on a PC without Visual Studio | **Untested.** Both present PCs have it, so another physical PC is needed. No virtual machine or Windows Sandbox. See [RELEASING.md](RELEASING.md#test-h12) |

**Windows 10: a short regression only,** because the same library was already measured there. Run on 2026-12-31 with the unchanged test kit `77c957bd...`, see [HARDWARE_TESTS.md](HARDWARE_TESTS.md#short-regression-on-windows-10). ChatGPT confirmed the results.

| | Test | Why | Result |
|---|---|---|---|
| [x] | **H2** | Handles, the one thing where Windows 10 behaves differently | Passed: 0 handles, -0.05 MB, 97.7 to 99.3 % of the offered rate |
| [x] | **H4 with H5**, once | The new timing with the notices of Windows 10 | Passed: lost after 49 ms, listed after 1080 ms, first frame after 332 ms |
| [x] | **H8 and H11** | The new viewer package | Passed, by hand |

**Useful, or name them as untested in the release:** a camera that sends NV12, MJPEG or RGB32, two cameras at once, the viewer at 150 % display scaling and on two screens.

**Linux** leaves the experimental state only after H1 to H7 on a real Linux PC with a real camera, and the viewer on Wayland.

## 4. Preparing the release

- [x] SDK, viewer and test kit made again with the handle fix. They hold exactly the library that was tested with the camera.
- [x] SDK and `WebcamInterfaceExample` tested with the new packages, with the test pattern.
- [x] Linux SDK made again as an experimental version. All tests pass in an emulated PC with fake cameras.
- [x] Dependencies, checksums, licence texts, notice and Qt source checked with `tools/check_packages.ps1`.
- [x] Development preview of the SDK for the Author's own projects, made from a committed state.
- [x] Run all automatic tests on the final code, and the old 1.0 program with the final DLL. Done on 2026-12-31 at `593a1bb`; only documents changed after it. Windows Release 179 of 179, Debug 177 and 2 skipped as documented, portable 18 of 18, AddressSanitizer 160 of 161 with the documented exception. Linux was not repeated, because its code has not changed since `e69734b`.
- [x] Windows release candidate 1 in `out/release_candidate_1`: SDK (`7880ef28...`), viewer (`30dce492...`), Qt source (`cd837bb9...`), and the test kit (`77c957bd...`) for H12. These are the very files of the hardware tests, not built again. A fresh build of `593a1bb` has the same machine code.
- [x] Candidate 1 reviewed: ChatGPT confirmed the checksums, the 156 files of the review package and the results archive.
- [x] Candidate 1 kept in `out/release_candidate_1`, with a copy outside the project folder. The files to publish are in `out/release_upload`.
- [x] Instructions with the licence duties in [RELEASING.md](RELEASING.md), and the release text in [RELEASE_NOTES.md](RELEASE_NOTES.md), written for a prerelease.
- [x] The Author's decision to go ahead with the prerelease `v1.0.0-rc.1` without H12.
- [x] Version and date in `CHANGELOG.md` for rc.1.
- [ ] H12, before the stable release. Then adapt the changelog and the release text.
- [ ] Push, merge and tag, each only with the Author's permission.
- [ ] Decide whether the GitHub repository, private on 2026-12-31, becomes public. Only with the Author's permission.
- [ ] Upload the viewer **and Qt's source** in the same release, then publish, only with the Author's permission.
- [ ] Download the published files again and compare the checksums.

## 5. Known limits that the release must name

- H12, if it is still untested.
- One camera model with YUY2 only, its need for `assume_progressive`, and its lower frame rate in some tests.
- The first picture 4.4 s after plugging in on Windows 11, limit 5 s.
- Windows 10 tested on one PC. H1 and H7 narrowly missed the frame rate there on 2026-12-30 and were not repeated.
- A new capture for each start should still lose handles on Windows 10.
- The programs are not signed, so Windows may warn after a download.
- With AddressSanitizer, `DLL.ExportsAndDependencies` fails as documented, because of the checker's own DLL. No memory error was found.
- Linux is experimental and only offered as source.
