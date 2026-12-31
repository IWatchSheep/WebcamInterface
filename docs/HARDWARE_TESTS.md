# Hardware tests

Tests with a real camera, described in Milestone 2 of the [project plan](../PROJECT_PLAN.md). They print numbers only. No picture is shown, saved or sent. Each test needs the Author's permission.

## Equipment

| | |
|---|---|
| Computer | One PC with Windows 11 Pro, build 26200, since 2026-12-30 build 26300 |
| Camera | "USB 2.0 Camera". It has no indicator light, so the light tests are **not applicable** to it |
| Second PC | Windows 10 Pro 22H2 (build 19045), Intel Core i7-4790, 16 GB. Camera: Blackweb BWA22HO004C, which Windows also calls "USB 2.0 Camera" (driver `usbvideo` 10.0.19041.7940). Results in the next section |

## Results

| # | Date | Command | Result |
|---|---|---|---|
| H1, first attempt | 2026-12-29 | `capture_probe --camera "USB 2.0 Camera" --seconds 3` | **Failed.** No frame was accepted |
| H1, second attempt | 2026-12-29 | The same with `--assume-progressive` | Probe `OK`, but **H1 not passed**: 15 instead of 30 fps |
| Viewer, by hand | 2026-12-30 | The Author started `webcam_viewer` from `WebcamViewer-1.0.0-win64.zip`, chose the camera and pressed Start | **Live video works.** 15.0 pictures per second, 4 ms old |
| Rate check | 2026-12-30 | `camera_rate_check --camera "USB 2.0 Camera" --seconds 5` | 15 fps without this library too, in all three formats |
| **H2 with the changed library** | 2026-12-31 | On the second PC, see [below](#h2-with-the-changed-library-on-windows-10) | **Handles resolved: +0.** H2 **not passed**, only because of the frame rate |
| **Final tests, H1 to H11** | 2026-12-31 | `FINAL_TESTS.cmd` on the main PC (Windows 11), see [below](#final-tests-on-windows-11) | **All passed.** H3 and H6 in a second try, because the first one was not set up |
| **Short regression: H2, H4, H5, H8, H11** | 2026-12-31 | `FINAL_TESTS.cmd` on the second PC (Windows 10), see [below](#short-regression-on-windows-10) | **All passed.** H2 for the first time on Windows 10 |
| H1 to H11 | 2026-12-30 | On the second PC, see below | H1, H2 and H7 **not passed** (rate, and H2 handles). The others pass, except the timing of H5, which is open. H12 and H13 not run |

### Viewer with a real camera, by hand

Done and reported by the Author on 2026-12-30, with the packaged program and not a build from the source folder. This was the first live picture of this version. The status line showed: On, 640 x 480 YUY2, 15.0 pictures per second, 4 ms old. *Treat as progressive* was on, colours and brightness range were automatic.

This is not H8 to H11 yet. Ten starts and stops, unplugging, a judgement of colours and movement, and closing the window while the camera runs were not part of the report. The package had SHA-256 `b48cd938...` and was made before the fixes of the second ChatGPT review.

### H1, first attempt

- The camera opened, and its first picture was marked as interlaced. The library refuses such video unless `assume_progressive` is set. The probe reported `WC_ERROR_CAPTURE_FAILED` (-7) with Windows code `0xC00D36B4`.
- The message named the cause and the option to use.
- The capture closed 280 ms after the failure. The whole program took less than a second and ended with exit code 1. No probe process was left.
- Not known from this run: size, frame rate and timing.

**Cause.** The video format itself does not say "interlaced", because such a format is refused earlier with another message. Only the mark on the single picture says so. The older Godot version needed *Assume progressive* with its test webcam too. Whether the video is really interlaced can only be judged by eye: moving edges would then look like a comb.

### H1, second attempt

| | Measured | Limit in the plan | |
|---|---|---|---|
| Format | 640x480, YUY2, 30 fps offered | | |
| First frame | Not printed. The whole run took 3.9 s, so well under 5 s | 5 s | Met |
| Frames | 47 taken, 0 skipped | | |
| Rate | 14.98 fps, 50 % of the offered rate | 80 % | **Not met** |
| Longest gap | 80 ms | 500 ms | Met |
| Oldest frame when taken | 20 ms | | |
| Closing | 265 ms | 2 s | Met |
| Camera light off | The camera has no light | 2 s | Not applicable |

**The rate.** The probe skipped no frame, so the frames were not lost between the library and the probe. Many webcams halve their rate in a dark room to expose each picture longer, and almost exactly 15 fps would fit that. This is a guess: the light in the room was not recorded, and a cause in the library or the driver is not ruled out.

**Checked without a camera on 2026-12-30.** With the test pattern, the same reading loop reached 29.8 to 30.0 fps in six captures in a row, and 30.0 fps with the virtual camera of the Linux kernel. This speaks against a fault in the shared part of the library. It says nothing about the camera, its driver or the Windows part.

**Again 15.0 on 2026-12-30** in the viewer. The light in the room was again not recorded. The rate is even and exactly half, and the pictures are only 4 ms old, so nothing is piling up. A camera that exposes each picture for longer than 33 ms would look just like this. A program that is too slow would give uneven gaps or skipped pictures. This is still a conclusion and not a measurement. Windows lists the camera with Microsoft's own driver (`usbvideo`), directly on a USB 3 port of the PC.

**The light in the viewer test,** as the Author reported later: the room light was on, with a bulb that is not very bright.

### Where the 15 fps come from

On 2026-12-30, with the Author's permission: `camera_rate_check --camera "USB 2.0 Camera" --seconds 5`, with a time limit of 45 seconds. It does not use this project's library. It ended by itself after 16 seconds with `OK`. Afterwards no process was left, Windows' camera service had stopped, and the camera's video part was in its low-power state (D3).

| Format, 30 fps offered | By time stamps | By arrival | Between pictures | Exposure the camera reports |
|---|---|---|---|---|
| YUY2 | 14.98 fps | 14.98 fps | 64 to 80 ms | 15.6 ms, automatic |
| NV12 | 14.99 fps | 14.94 fps | 64 to 80 ms | 15.6 ms, automatic |
| MJPEG | 14.99 fps | 14.94 fps | 64 to 80 ms | 15.6 ms, automatic |

| Possible cause | After this measurement |
|---|---|
| This project's library | **Ruled out as the cause.** The rate is the same without it |
| Too little room on the USB connection | Unlikely. Compressed MJPEG is just as slow |
| Long exposure in weak light | Not supported: 15.6 ms would allow 30 fps. Not ruled out, because some cameras report a wrong value in automatic mode, and this one does not say whether it may lower its rate |
| The camera itself | Fits |
| Windows, its driver or the USB port of this PC | Fits |

**Next step.** The same tool in bright light, and with the same camera on the second PC. See `testkit/TESTING_GUIDE.md`, part B1.

At that time H1 stayed **not passed**. The limit of 80 % stays as it is. On 2026-12-31 the same camera model on the same PC reached 99.8 %, see the next section, also about the light.

## Final tests on Windows 11

On the main PC (Windows 11 Pro, build 26300.10253, driver `usbvideo` 10.0.26100.10248) on 2026-12-31 from 03:36 to 04:26, and H3 and H6 again from 04:33 to 04:39. The Author ran `FINAL_TESTS.cmd` and confirmed each camera test. Test kit `77c957bd...`, library `72a05835...`, `capture_probe` `836c2d9e...`. Camera: "USB 2.0 Camera", `VID_1BD1&PID_284F`, the model of the earlier tests. The kit's checksums were right, every program ended by itself, and no process was left.

| # | Measured | Result |
|---|---|---|
| H1 | First frame 410 ms, **29.94 fps (99.8 %)**, longest gap 48 ms, closed after 266 ms | **Passed** |
| H2 | 21 of 21 captures: first frame 332 to 357 ms, 99.2 to 99.3 %, longest gap 49 ms, stopped after 262 to 312 ms. From round 5 to 20: 0 handles, -0.34 MB | **Passed** |
| H3, 04:34 | With the Camera app open: error `0xC00D3704` within 112 ms, no frame, closed at once | **Passed** |
| H3Recovery | First frame 387 ms, longest gap 80 ms, closed after 279 ms. 15.0 fps (49.9 %), see "The frame rate" | **Passed.** The rate belongs to H1 |
| H4 | Three times: reported as lost 23, 43 and 30 ms after the last frame, stopped after 15, 15 and 0 ms, cleanup confirmed | **Passed** |
| H5 | Three times: listed 1126, 1120 and 1147 ms after Windows' first notice, first frame 4432, 4409 and 4393 ms after the start | **Passed.** The first frame is close to its limit, see below |
| H6, 04:38 | With the switch off: error `0x80070005` (access denied) within 171 ms, no frame, closed at once | **Passed** |
| H6Recovery | First frame 392 ms, longest gap 64 ms, 95.9 %, closed after 267 ms | **Passed** |
| H7 | 30 minutes: 53,842 frames, 0 skipped, 29.91 fps (99.7 %), longest gap 49 ms, +0.01 MB and +0.9 handles against minutes 5 to 10, closed after 310 ms | **Passed** |
| H8 | Ten starts and stops in the viewer | Passed, by hand |
| H9 | Unplugged: a clear message. Same port, Refresh, Start: live again | Passed, by hand |
| H10 | Skin, white, black and a waving hand looked natural. Automatic colours and range, *Treat as progressive* on | Passed, by eye |
| H11 | Viewer closed while the camera ran: no process left after 10 seconds | Passed, by hand |

**H13, the independent example project,** at 04:44 and 04:45. Commit `d438da6` in a separate copy, built with preview SDK 2 (the same library `72a05835...`). The Author's own project folder was not touched.

| Program | Measured | Result |
|---|---|---|
| `frame_example "USB 2.0 Camera" --assume-progressive` | 78 pictures in 3 seconds including the start, average brightness 42.4 %, exit code 0 | **Passed, with the camera** |
| `console_example` | First picture 640 x 480, 60 pictures in 2 seconds, exit code 0 | **Works, with the test pattern** |

**H13 is passed.** The plan first asked for both programs with a camera. `console_example` cannot do that: it is the smallest program for the SDK and never uses a camera, by design. After these runs, on 2026-12-31, the Author explicitly approved this clarification of the requirement: `console_example` captures frames from the built-in test pattern, `frame_example` from a physical webcam. Both results above stay as they were measured.

**The first try of H3 and H6** (03:41 and 03:43) does not count. The camera ran at 99.7 % in both, and the kit marked H6 as `FAILED`. It was not a fault of the library:

- **H6:** the switch had not been moved. Windows' record of camera access (`ConsentStore\webcam` in the registry) was last changed on 2026-12-27 when it was read after the first round. In the second try it changed at 04:39:00, between H6 and H6Recovery.
- **H3:** the last start of the Camera app that Windows noted was before H1, and the camera was free. When the app really used the camera, Windows did not share it.

The first results are kept beside the second ones.

**H5, for the first time with a real camera.** Windows' first notice was about the USB device, and the camera itself followed 1050 to 1057 ms later. All notices were matched to this camera, and none was uncertain. The time to the first frame after plugging in, 4.4 s, is much longer than the usual 0.35 s and leaves only 0.6 s to the limit of 5 s. On Windows 10 it was 336 to 346 ms with the library before its last change, and 332 ms with exactly this library in the [short regression](#short-regression-on-windows-10). So the library alone does not explain the 4.4 s. Whether Windows 11, its driver or the PC does was not measured. **It is recorded as passed, with a limited margin.** The Author decided on 2026-12-31 to make no further performance changes before the release.

**The frame rate.** In its usual place, the camera sent nearly all of the 30 pictures it offers, for 30 minutes without a drop. In H3Recovery it sent 15.0. The Author had turned it towards a dimly lit part of the room for that test, as they reported. H6Recovery, four minutes later, reached 95.9 %. So the light is the likely reason for the 15 and 24 fps of earlier runs, which were the same without this library. It was not measured, and the exposure that the camera reports does not show it. Those rates were no fixed limit of the camera.

## Short regression on Windows 10

On the second PC (Windows 10 Pro 22H2, build 19045.7943, driver `usbvideo` 10.0.19041.7940) on 2026-12-31 from 04:58 to about 05:03, run by the Author with `FINAL_TESTS.cmd`. It is the same test kit as on Windows 11 (`77c957bd...`), so also the same library `72a05835...` and `capture_probe` `836c2d9e...`. The kit's checksums were right, every program ended by itself, and no process was left. Only these tests were planned.

| # | Measured | Result |
|---|---|---|
| H2 | 21 of 21 captures: first frame 331 to 427 ms, **29.30 to 29.80 fps (97.7 to 99.3 %)**, longest gap 64 ms, stopped after 453 to 500 ms. From round 5 to 20: **0 handles** (265 after every round), -0.05 MB. 3 pictures skipped in all | **Passed** |
| H4, once | Reported as lost 49 ms after the last frame, `0xC00D3EA2`, stopped after 203 ms | **Passed** |
| H5, once | Listed 1080 ms after Windows' first notice, first frame 332 ms after the start | **Passed** |
| H8 | Ten starts and stops in the viewer | Passed, by hand |
| H11 | Viewer closed while the camera ran: no process left after 10 seconds | Passed, by hand |

- **H2 is now passed on Windows 10.** Before, only the frame rate was missing. No limit and no code was changed in between. The instructions ask for a bright place, but the light of this run was not recorded. So the result fits the light as the reason for the 15 fps of the earlier run, and does not prove it.
- **H1 and H7 were not repeated here.** Their last result on this PC is from 2026-12-30: not passed, with 78.6 to 79.7 % of the offered rate. They are passed on Windows 11.
- **H5 with Windows' notices** now works on Windows 10 too. The notice about the USB device came first, and the camera itself followed 1012 ms later.
- ChatGPT reviewed the results independently and confirmed that all planned tests passed.
- The PC has Visual Studio, so this is not H12.

The raw files are in `out/final_tests_win10/results_2026-12-31`, with the archive as it came from that PC (SHA-256 `d0fb24af...`). They are not in Git.

## Second PC, 2026-12-30

Run by the Author with ChatGPT, using the test kit `WebcamInterface-TestKit-1.0.0-win64` and its scripts. The result files are kept in the test kit's `results` folder. Claude only read them. H8, H9 and H11 were done by hand with the viewer and have no result file.

| # | Result | Against the limits |
|---|---|---|
| H1 | After a reconnection and after each recovery: first frame after 386 to 440 ms, 23.57 to 23.90 fps, longest gap 49 to 78 ms, closed after 471 to 490 ms. In bright light | **Not passed: 78.6 to 79.7 % of the offered rate, limit 80 %.** Everything else met |
| H1, 17:28 | Failed with `0xC00D3704` (`MF_E_HW_MFT_FAILED_START_STREAMING`). Webcam Viewer was still using the camera, as the Author and ChatGPT confirmed | Not a library fault. The message came within 215 ms and the capture closed |
| H2 | 20 rounds in one process and one in a new process, all `OK`, 23.46 to 23.95 fps | **Not passed.** Exactly 17 more handles after every round from the second on: 255 from round 5 to 20, limit 10. Memory +0.17 MB, within the limit. Rate 78.2 to 79.8 %, limit 80 %. See "H2: handles" below |
| H3 | While another program used the camera: `0xC00D3704` with a message within 216 ms, closed. After that program was closed, H1 passed (apart from the rate) | Passed |
| H4 | Three times: reported as lost 48, 50 and 68 ms after the last frame, `0xC00D3EA2` (`MF_E_VIDEO_RECORDING_DEVICE_INVALIDATED`), stopped after 200 to 237 ms | Passed |
| H5 | Three times listed again and started in the same process: listed after 15.5, 4.8 and 20.1 s, first frame after 336 to 346 ms | Works 3 of 3 times. **Timing open:** the time starts when the probe asks for the camera to be plugged in, so it includes the Author's own delay. The 15 s limit stays. Since 2026-12-31 the probe measures from Windows' first notice, see [DEVELOPMENT.md](DEVELOPMENT.md#timing-a-returned-camera). Repeated and passed on 2026-12-31, see [above](#short-regression-on-windows-10) |
| H6 | Camera access switched off: `MFCreateDeviceSource failed (0x80070005)` within 200 ms, no frame. Switched on: H1 passed (apart from the rate) | Passed |
| H7 | 30 minutes: 43,055 frames, 46 skipped, 23.918 fps, longest gap 96 ms. Memory +0.16 MB and handles +0.5 against minutes 5 to 10 | **Not passed: 79.7 % of the offered rate, limit 80 %.** Everything else met |
| H8 | Ten starts and stops in the viewer | Passed, by hand |
| H9 | Unplugging while the viewer ran: a clear message, then it started again | Passed, by hand |
| H10 | Colours and movement judged by eye: the camera's quality is limited but it generally works | **Provisional** |
| H11 | Viewer closed while the camera ran: no process left after 10 seconds | Passed, by hand |
| H12, H13 | | **Not run.** H12 needs a PC without Visual Studio |

**The rate.** `camera_rate_check`, which does not use this library, measured 23.94 to 23.99 fps by the camera's own time stamps in YUY2, NV12 and MJPEG, with an exposure of 15.6 ms that would allow 64 fps. In normal room light the same camera gives 15 fps. The camera delivers about 24 of the 30 pictures it offers, so the library is not the cause. The limit of 80 % (24 fps) stays unchanged, and H1, H2 and H7 are recorded as narrowly **not passed**.

### H2: handles

After the first start in a process, the library and Windows keep about 45 handles that they need again later. After that, every further start and stop of the camera keeps exactly 17 handles more, without levelling off within 20 rounds. During one long capture (H7) the number stays flat. So the loss comes with opening and closing the camera, not with pictures.

Investigation without a camera, on the second PC on 2026-12-30 with `lifecycle_check`, each in a new process:

| What repeats | Rounds | Handles from round 5 to the last |
|---|---|---|
| The library with the test pattern: start, 30 frames, stop, confirmed cleanup | 50 | 0 |
| The library's real Media Foundation session code with fake Media Foundation calls (`MF.RepeatedSessionsKeepHandles`) | 55 | At most 4 allowed; a deliberate loss of one handle per session was caught |
| COM and Media Foundation started and shut down, in a new thread each round | 100 | 0 (3 once in round 1) |
| The same, with Media Foundation kept started for the whole run | 100 | 0 |
| Listing the cameras with plain Media Foundation | 50 | 0 |
| Listing the cameras with the library | 50 | 0 |

Starting and stopping Media Foundation, listing, and the library's own threads, events and objects do not lose handles. What remains is opening, reading from and closing the real camera, in the library or below it. The next tests need the camera and its own permission: the same loops with plain Media Foundation (`open`, `sync`, `async`) and with the library (`library`), each also with `--persistent-mf`.

**With the camera,** on 2026-12-30 with the Author's permission: 14 runs with `tools/lifecycle_series.ps1` (pilot, main and long series), each in a new process under a time limit. All ended with `OK`, no process was left, every asynchronous callback was released, and every round negotiated YUY2 640x480 30/1 fps, progressive. No picture was shown, saved or sent. The logs are in `out/lifecycle/` on the second PC.

| What repeats, from round 5 on | Media Foundation started for each round | Kept started for the whole run |
|---|---|---|
| Plain MF: create the camera source, shut it down, read nothing (`open`) | +17.00 per round, all `EtwRegistration` | 0 |
| Plain MF: synchronous reading (`sync`) | +17.00, all `EtwRegistration` | 0 |
| Plain MF: reading like the library (`async`) | +17.00, all `EtwRegistration` (100 rounds: the same) | 0 |
| The library (`library`) | +17.00, all `EtwRegistration` (100 rounds: the same) | 0 |

**Confirmed by these measurements:**

- The 17 handles of H2 are `EtwRegistration` handles, registrations for Windows event tracing. No other type grows: not threads, events, files or ALPC ports.
- Plain Media Foundation without any code of this library loses exactly the same, even when it only creates the camera's source and shuts it down. The library adds nothing measurable.
- They are lost only when Media Foundation is shut down and started again around a camera session. If it stays started, nothing grows, with or without the library. Without a camera, shutting it down and starting it again loses nothing.
- The loss does not level off within 100 rounds, and closing the library does not give the handles back. Private memory grows with them, about 14 KB per round.

**Not confirmed, still hypotheses:** which Windows component registers them (perhaps part of the Windows 10 camera path that is loaded with the camera's source), whether the kernel driver plays any part, and whether Windows 11 behaves the same. What the library does about it is under "What the library does now" below.

### H2 on Windows 11, without a camera

On the main PC (Windows 11 Pro, now build 26300) on 2026-12-30, at commit `e521cc6`: the five runs of the `NoCamera` series with the same arguments, as five processes at the same time. All `OK`, and from round 5 to the last +0 handles each: `pattern` 50 rounds, `com-mf` 100, `com-mf` kept started 100, `list` 50, `library-list` 50. This is the same as on Windows 10. The same with only COM kept started: +0 as well.

### H2 on Windows 11, with the camera

On the main PC on 2026-12-30 at commit `3481e91`, with the Author's permission: `lifecycle_series.ps1` with `Pilot` (4 runs of 5 rounds) and `Compare`, 142 camera starts. The Author confirmed that it is the same physical camera as on the second PC (Blackweb BWA22HO004C, here `VID_1BD1&PID_284F`, driver `usbvideo` 10.0.26100.10248).

| What repeats, 20 rounds, from round 5 on | Started for each round | Only COM kept started | COM and Media Foundation kept started |
|---|---|---|---|
| Plain MF: create the camera source, shut it down (`open`) | 0 | 0 | 0 |
| The library (`library`) | 0 | 0 | 0 |

- All 11 runs ended with `OK` by themselves. No process was left, and `async` in the pilot ended with 0 callbacks alive. Every run that read frames negotiated YUY2 640x480 30/1 fps.
- **The loss of 17 `EtwRegistration` handles per round does not happen on this PC.** The camera is the same, so the camera alone does not cause it. The two PCs also differ in Windows version, driver version and hardware. Windows 10 is the likely difference, but this comparison does not prove it.
- Which of COM and Media Foundation prevents the loss could not be seen here, because nothing is lost. The second PC showed it, see the next section.
- The camera's power state, read from outside about three times a second, went to D0 in each round and back to D3 after it. With COM and Media Foundation kept started and 10 s of rest after a round, the camera stayed in D3 for the whole rest. So keeping them started does not keep the camera on.

This is not the test H2 itself, which uses `capture_probe` and also judges the rate. H2 stays **not passed**.

### H2 on Windows 10: only COM is enough

On the second PC (Windows 10 Pro 22H2, build 19045, driver `usbvideo` 10.0.19041.7940) on 2026-12-30 at 23:33, run by the Author with the kit from `testkit/h2_compare`. It is the same program as on Windows 11 (`lifecycle_check.exe`, SHA-256 `b33d409c...`), the same camera (`VID_1BD1&PID_284F`) and the same series `Compare`. The library was the one **before** the change described below.

| What repeats, 20 rounds, from round 5 on | Started for each round | Only COM kept started | COM and Media Foundation kept started |
|---|---|---|---|
| Plain MF: create the camera source, shut it down (`open`) | **+255**, all `EtwRegistration` | 0 | 0 |
| The library (`library`) | **+255**, all `EtwRegistration` | 0 | 0 |

- 7 of 7 runs are valid, all 122 camera starts worked, and no process was left. All 11 checksums match. ChatGPT checked the results independently and came to the same numbers.
- **Keeping only COM started is enough.** Media Foundation may be started and shut down in every round.
- With only COM kept, the camera's power state still went back to D3 between the rounds. The run with 10 s of rest had both kept started, and the camera stayed in D3 for the whole rest. A long rest with only COM kept has not been measured.
- Which Windows component registers the handles is still unknown.

The logs are in `out/lifecycle/2026-12-30_233308_Compare_Win10_second_PC`, with the archive as it came from that PC. They are not in Git.

### What the library does now

Since 2026-12-31, a capture keeps COM started from its first camera start until it is given up. Each session still starts and ends COM and Media Foundation itself. See "Keeping COM started" in [DEVELOPMENT.md](DEVELOPMENT.md). It is tested with fake cameras and with the real one on both PCs, see the next two sections.

### The changed library on Windows 11

On the main PC (build 26300) on 2026-12-31 at 01:13, with the Author's permission: `Compare`, now with 8 runs and 124 camera starts. The library is the one of commit `35c7154` (`webcam_interface.dll`, SHA-256 `72a05835...`). `lifecycle_check.exe` (`a8760c01...`) now waits until the capture is freed before it measures "after closing".

| | Result |
|---|---|
| Runs | 8 of 8 `OK`, ended by themselves, no process left |
| **Handles**, round 5 to 20 | **0 in all six runs that are judged**, limit 10. This includes `library`, where nothing but the library keeps COM started |
| Cleanup | Confirmed in all five library runs. The capture was freed 27 to 37 ms after closing began |
| Idle, library alone (`library-idle`, 2 x 10 s) | The camera stayed in D3 for the whole rest, both times. +0 handles |
| **Frame rate** | **Not measured.** This series does not judge it, `capture_probe` does |

So keeping COM started in the library does no harm here and does not keep the camera on. **It does not show that the loss is cured,** because this PC never had it. The next section does. The logs are in `out/lifecycle/2026-12-31_011305_Compare`, not in Git.

### H2 with the changed library on Windows 10

On the second PC (build 19045, driver `usbvideo` 10.0.19041.7940) on 2026-12-31 at 01:35, run by the Author with the kit from `testkit/h2_compare`. Same camera, same DLL (`72a05835...`) and same `lifecycle_check.exe` (`a8760c01...`) as in the section above. All 145 camera starts worked, and no process was left. All 15 checksums match. ChatGPT checked the results independently and came to the same numbers.

**Part 1, `Compare`,** 8 of 8 runs valid, handles from round 5 to 20, limit 10:

| | Started for each round | Only COM kept started | COM and Media Foundation kept started |
|---|---|---|---|
| Plain MF (`open`), without the library | **+255**, all `EtwRegistration` | 0 | 0 |
| The changed library (`library`) | **0** | 0 | 0 |

The first column decides: the PC still loses handles without the library, and the library now loses none without help from the test program. Alone and with 10 s of rest (`library-idle`), the camera went back to D3 and stayed there.

**Part 2, the formal test H2** with `capture_probe` (`8d1d6566...`), 20 rounds in one process and one in a new process:

| | Measured | Limit | |
|---|---|---|---|
| Handles, round 5 to 20 | 0. The count was 264 after every round | 10 | Met |
| Private memory, round 5 to 20 | +0.13 MB | 5 MB | Met |
| First frame | 401 to 486 ms | 5 s | Met |
| Longest gap | 81 ms | 500 ms | Met |
| Stopping | 463 to 501 ms | 2 s | Met |
| Skipped frames | 0 | | |
| Capture freed | Confirmed in both processes | | |
| **Rate** | **14.90 to 14.92 fps, 49.7 % of the offered rate** | 80 % | **Not met, 0 of 21** |

- **The handle loss is resolved for repeated sessions with one capture.** A new capture for every session was not measured. On Windows 10 it should still lose handles.
- **H2 stayed not passed in this run,** because of the rate alone. No limit was changed. It passed later that day, see [Short regression on Windows 10](#short-regression-on-windows-10).
- **About the rate.** On 2026-12-30 the same test reached 23.5 to 24.0 fps here, in light noted as bright. The light of this run was not recorded. 15 fps is what this camera gives in normal room light, also without this library. The new code is unlikely to be the reason: the evening before, the `library` runs with the **old** library took as long (68 s) and kept the camera on as long in each round (about 2.6 s). `camera_rate_check` was not run beside this test, so this is a conclusion and not a measurement.

The logs are in `out/lifecycle/2026-12-31_013521_Compare_H2_Win10_second_PC`, with the archive as it came from that PC (SHA-256 `241484fb...`). They are not in Git. What remains before a release is in [RELEASE_CHECKLIST.md](RELEASE_CHECKLIST.md).

## Commands for the next tests

Each one turns the camera on and needs its own permission. `capture_probe` now also prints the time to the first frame, the share of the offered rate, handles and memory. In a long run it measures handles and memory every 10 seconds, prints them with the rate every minute, and compares the end with minutes 5 to 10, as H7 asks. Too much growth ends in `FAILED`.

On the second PC, `camera_test.ps1` from the test kit runs these commands with a time limit.

| # | Command, after `capture_probe --camera "USB 2.0 Camera" --assume-progressive` |
|---|---|
| H1 | `--seconds 3`, in bright light |
| H2 | `--seconds 2 --repeat 20`, then `--seconds 2` in a new process |
| H3, H6 | `--seconds 3`, while another program uses the camera or Windows blocks it. Then the same again without that (`H3Recovery`, `H6Recovery`). Recovery and frame rate are judged separately |
| H4, H5 | `--seconds 30 --wait-for-return`, three times. Unplug the camera when asked, and plug it in again **in the same port**. This camera is recognised by its model and port, and another one is never started |
| H7 | `--seconds 1800` |
| H8 to H11 | With `webcam_viewer`, see the project plan |

## Virtual camera on Linux

Not a hardware test. On 2026-12-30, `vivid` in an emulated PC with Ubuntu 26.04 gave: 30.1 fps, ten starts without growing memory, a clear error for a busy camera, "disconnected" 8 ms after the last frame, and 30.1 fps again after plugging in, in the same process. A camera replaced between the list and the start was refused as stale. The library before this fix started the new camera without a word.

## 30 minutes with the test pattern

Not H7, which needs the camera. On 2026-12-30, on the Windows PC while it was also building and testing: 53,996 frames taken, 6 skipped, 29.996 fps, longest gap 95 ms. Memory grew by 0.14 MB and handles by 0.
