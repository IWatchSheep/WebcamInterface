# Hardware tests

Tests with a real camera, described in Milestone 2 of the [project plan](../PROJECT_PLAN.md). They print numbers only. No picture is shown, saved or sent. Each test needs the Author's permission.

## Equipment

| | |
|---|---|
| Computer | One PC with Windows 11 Pro, build 26200 |
| Camera | "USB 2.0 Camera". It has no indicator light, so the light tests are **not applicable** to it |
| Second PC | For independent tests of the finished packages. Being set up, nothing tested yet |

## Results

| # | Date | Command | Result |
|---|---|---|---|
| H1, first attempt | 2026-12-29 | `capture_probe --camera "USB 2.0 Camera" --seconds 3` | **Failed.** No frame was accepted |
| H1, second attempt | 2026-12-29 | The same with `--assume-progressive` | Probe `OK`, but **H1 not passed**: 15 instead of 30 fps |
| Viewer, by hand | 2026-12-30 | The Author started `webcam_viewer` from `WebcamViewer-1.0.0-win64.zip`, chose the camera and pressed Start | **Live video works.** 15.0 pictures per second, 4 ms old |
| Rate check | 2026-12-30 | `camera_rate_check --camera "USB 2.0 Camera" --seconds 5` | 15 fps without this library too, in all three formats |
| H2 to H13 | | | **Not run yet** |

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

H1 stays **not passed**, and the limit of 80 % stays as it is.

## Commands for the next tests

Each one turns the camera on and needs its own permission. `capture_probe` now also prints the time to the first frame, the share of the offered rate, handles and memory. In a long run it measures handles and memory every 10 seconds, prints them with the rate every minute, and compares the end with minutes 5 to 10, as H7 asks. Too much growth ends in `FAILED`.

On the second PC, `camera_test.ps1` from the test kit runs these commands with a time limit.

| # | Command, after `capture_probe --camera "USB 2.0 Camera" --assume-progressive` |
|---|---|
| H1 | `--seconds 3`, in bright light |
| H2 | `--seconds 2 --repeat 20`, then `--seconds 2` in a new process |
| H3, H6 | `--seconds 3`, while another program uses the camera or Windows blocks it |
| H4, H5 | `--seconds 30 --wait-for-return`, three times. Unplug the camera when asked, and plug it in again **in the same port**. This camera is recognised by its model and port, and another one is never started |
| H7 | `--seconds 1800` |
| H8 to H11 | With `webcam_viewer`, see the project plan |

## Virtual camera on Linux

Not a hardware test. On 2026-12-30, `vivid` in an emulated PC with Ubuntu 26.04 gave: 30.1 fps, ten starts without growing memory, a clear error for a busy camera, "disconnected" 8 ms after the last frame, and 30.1 fps again after plugging in, in the same process. A camera replaced between the list and the start was refused as stale. The library before this fix started the new camera without a word.

## 30 minutes with the test pattern

Not H7, which needs the camera. On 2026-12-30, on the Windows PC while it was also building and testing: 53,996 frames taken, 6 skipped, 29.996 fps, longest gap 95 ms. Memory grew by 0.14 MB and handles by 0.
