# Hardware tests

Tests with a real camera, described in Milestone 2 of the [project plan](../PROJECT_PLAN.md). They print numbers only. No picture is shown, saved or sent. Each test needs the Author's permission.

## Equipment

| | |
|---|---|
| Computer | One PC with Windows 11 Pro, build 26200 |
| Camera | "USB 2.0 Camera" |

## Results

| # | Date | Command | Result |
|---|---|---|---|
| H1, first attempt | 2026-12-29 | `capture_probe --camera "USB 2.0 Camera" --seconds 3` | **Failed.** No frame was accepted |
| H1, second attempt | 2026-12-29 | The same with `--assume-progressive` | Probe `OK`, but **H1 not passed**: 15 instead of 30 fps. Light not confirmed yet |

### H1, first attempt

- The camera opened, and its first picture was marked as interlaced. The library refuses such video unless `assume_progressive` is set. The probe reported `WC_ERROR_CAPTURE_FAILED` (-7) with Windows code `0xC00D36B4`.
- The message named the cause and the option to use.
- The capture closed 280 ms after the failure. The whole program took less than a second and ended with exit code 1. No probe process was left.
- Not known yet: size, frame rate, timing, and whether the camera light went off. Only the Author can see the light.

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
| Camera light off | To be confirmed by the Author | 2 s | Open |

**The rate.** The probe skipped no frame, so the frames were not lost between the library and the probe. Many webcams halve their rate in a dark room to expose each picture longer, and almost exactly 15 fps would fit that. This is a guess: the light in the room was not recorded, and a cause in the library or the driver is not ruled out.

**Checked without a camera on 2026-12-30.** With the test pattern, the same reading loop reached 29.8 to 30.0 fps in six captures in a row, and 30.0 fps with the virtual camera of the Linux kernel. This speaks against a fault in the shared part of the library. It says nothing about the camera, its driver or the Windows part.

**Next step.** Repeat H1 in bright light. If the rate stays at 15 fps, look for the cause before changing the limit.

## Commands for the next tests

Each one turns the camera on and needs its own permission. `capture_probe` now also prints the time to the first frame, the share of the offered rate, handles and memory.

| # | Command, after `capture_probe --camera "USB 2.0 Camera" --assume-progressive` |
|---|---|
| H1 | `--seconds 3`, in bright light |
| H2 | `--seconds 2 --repeat 20`, then `--seconds 2` in a new process |
| H3, H6 | `--seconds 3`, while another program uses the camera or Windows blocks it |
| H4, H5 | `--seconds 30 --wait-for-return`, three times. Unplug the camera when asked, and plug it in again |
| H7 | `--seconds 1800` |
| H8 to H11 | With `webcam_viewer`, see the project plan |

## Virtual camera on Linux

Not a hardware test. On 2026-12-30, `vivid` in an emulated PC with Ubuntu 26.04 gave: 30.1 fps, ten starts without growing memory, a clear error for a busy camera, "disconnected" 8 ms after the last frame, and 30.1 fps again after plugging in, in the same process.
