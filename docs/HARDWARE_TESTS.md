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

**Next step.** Repeat H1 in bright light. If the rate stays at 15 fps, look for the cause before changing the limit.
