# Hardware compatibility checklist

Copy the numbers from the `results` folder. Write **passed**, **failed**, **not run** or **not applicable**. Leave nothing out because it failed.

## The PC

| | |
|---|---|
| Date | |
| Maker and model | |
| Processor and memory | |
| Windows version and build (`results`, `check_pc`) | |
| Smart App Control: on, off or evaluation | |
| Clean PC (no Visual Studio, Qt, CLion) | |
| Visual C++ runtime there before the tests | |
| Screen size and scaling | |
| Kit checksum matched | |

## Part A: packages without a camera

| # | Test | Result | Notes, exact messages |
|---|---|---|---|
| A1 | Checksums | | |
| A2 | Viewer starts, without a warning from Windows | | |
| A2 | Test pattern, about 30 pictures per second | | |
| A2 | Stop clears the picture. About shows the Qt notice | | |
| A3 | All files from the package or Windows | | |
| A4 | SDK probe **before** installing the Visual C++ Redistributable | | |
| A4 | SDK probe **after** installing it, only if it was needed | | |
| A5 | Diagnostic probe | | |

**H12** passes only on a clean PC, when the viewer runs without installing anything, the SDK runs with at most the documented Redistributable, and both then work with a camera.

## The camera

Copy this table for each camera.

| | |
|---|---|
| Name in the list | |
| Maker and model on the case | |
| USB port: 2 or 3, direct or through a hub | |
| Indicator light | None on "USB 2.0 Camera". Light tests: not applicable |
| Needs *Treat as progressive* | |

### Frame rate

| Light and port | Format | Camera's time stamps, fps | Arrival, fps | Exposure shown |
|---|---|---|---|---|
| Normal light | YUY2 | | | |
| Normal light | NV12 | | | |
| Normal light | MJPEG | | | |
| Bright light | YUY2 | | | |
| Bright light | NV12 | | | |
| Bright light | MJPEG | | | |

### Tests

| # | Limit | Measured | Result |
|---|---|---|---|
| H1 | First frame within 5 s. **Rate at least 80 % of the offered rate.** No gap over 500 ms. Closed within 2 s | | |
| H2 | 20 rounds and 1 new process, each within the H1 limits. From round 5 to 20 at most 10 more handles and 5 MB more memory | | |
| H3 | Frames, or an error with a message, within 15 s. Closed within 10 s | | |
| H3Recovery | After the other program is closed: every H1 limit except the rate. Write the rate beside it | | |
| H4, 1st | Reported as lost within 5 s of the last frame. Closed within 10 s | | |
| H4, 2nd | | | |
| H4, 3rd | | | |
| H5, 1st | Listed within 15 s of the first notice from Windows. First frame within 5 s of the start. Also write down the time since the request | | |
| H5, 2nd | | | |
| H5, 3rd | | | |
| H6 | An error with a message within 15 s and no frame. Closed within 10 s | | |
| H6Recovery | After access is allowed again: every H1 limit except the rate. Write the rate beside it | | |
| H7 | 30 minutes, no error, no gap over 1 s, at least 80 % of the offered rate, at most 5 MB and 10 handles more | | |
| H8 | Ten starts and stops in the viewer | | |
| H9 | Clear message when unplugged, then works again | | |
| H10 | Colours and movement look natural | | |
| H11 | Program ends when the window is closed | | |
| H13 | Examples with a camera. Needs Visual Studio, so do it last | | |

The limits are changed only by the Author, with a written reason.
