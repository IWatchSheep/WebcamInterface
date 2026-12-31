# Remaining work for the first stable release

State: 2026-12-31. Covers version 1.0.0 for Windows. H1 to H13 are the hardware tests in the [project plan](../PROJECT_PLAN.md), with results in [HARDWARE_TESTS.md](HARDWARE_TESTS.md). Each camera test needs the Author's permission.

## 1. Library defects

**No open defect is known in the library.**

- [x] 17 handles lost at each camera start on Windows 10: **resolved for repeated sessions with one capture**, confirmed with the camera on 2026-12-31.
- [ ] Documented limit, not planned to change: a program that creates a **new** capture for each session on Windows 10 should still lose handles, because Windows itself loses them. This case has not been measured.

One fault is in a test tool: `capture_probe --wait-for-return` measures H5 from its own request to plug the camera in, so it includes the person's delay.

- [ ] Measure H5 from the moment Windows reports the camera.

## 2. Hardware limitations

None of these can be solved by changing the library.

| Limitation | Effect |
|---|---|
| The Blackweb camera sends about 24 of 30 offered pictures per second in bright light and 15 in normal light. A tool without this library measured the same | **H1, H2 and H7 are not passed.** The limit stays at 80 % |
| It marks normal video as interlaced | Needs `assume_progressive` |
| It has no indicator light | Light tests do not apply |

- [ ] Run H1, H2 and H7 with a camera that really reaches 80 % of its offered rate. With the Blackweb camera they are not expected to pass.

## 3. Outstanding compatibility tests

**Needed before the release**

- [ ] **H4 and H5 with the current library.** Unplugging was tested before COM was kept started.
- [ ] **H7 with the current library**, 30 minutes. Can be the same run as in part 2.
- [ ] **H8, H9 and H11** with the new viewer package. They passed with the old one.
- [ ] **H10**, colours and movement by eye. Only provisional so far.
- [ ] **H12**, on a PC without Visual Studio. Both present PCs have it, so another PC is needed.
- [ ] **H13**, both example programs with a camera.

**Useful, or name them as untested in the release**

- [ ] Another camera model, and cameras that use NV12, MJPEG or RGB32
- [ ] Two cameras connected at once
- [ ] The viewer at 150 % display scaling and on two screens
- [ ] Linux with a real camera, and on Wayland. Until then, Linux stays an early version

## 4. Preparing the release

- [ ] **Make all packages again.** The SDK, viewer and test kit in `out/release` were made on 2026-12-30 and **do not contain the handle fix**. H8 to H13 must use the new ones.
- [ ] Run all automatic tests on the final commit, and the old 1.0 program with the final DLL.
- [ ] Build and test `WebcamInterfaceExample` with the new SDK.
- [ ] Offer the Qt source archive beside the viewer ZIP.
- [ ] Push, merge, tag and publish, each only with the Author's permission.

## Decisions for the Author

1. **Frame rate:** test with a faster camera, or release with H1, H2 and H7 openly listed as not passed?
2. **Windows 10:** officially supported, or only "tested on one PC"? The documents name Windows 11 only.
3. **Linux:** part of this release as an early version, or later?
