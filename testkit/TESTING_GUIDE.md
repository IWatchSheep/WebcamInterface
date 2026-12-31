# Testing guide for the second PC

This kit tests the ready-made Webcam Viewer and Windows SDK on a PC where nothing was developed. It answers three questions:

1. Do the packages run without Visual Studio, CLion or Qt?
2. Does the camera work there, and does it also send only 15 pictures per second?
3. Do starting, stopping, unplugging and long runs work with a real camera?

**Do part A before you install anything.** Installing a developer program can add missing files and hide a fault for good.

Do not change the BIOS, boot settings, virtualization or power settings for these tests, and do not enable Windows Sandbox or Hyper-V.

## What is in the kit

| File | Purpose |
|---|---|
| `packages` | Webcam Viewer ZIP and Windows SDK ZIP, unchanged release files |
| `diagnostics` | `camera_rate_check` and `capture_probe`. They bring their own Visual C++ files, so they run on any PC |
| `check_pc.ps1` | Checks the checksums and writes down Windows version, installed developer programs and cameras. Starts no camera |
| `check_viewer.ps1` | Opens the viewer for some seconds and lists where its files came from. Starts no camera |
| `camera_test.ps1` | Runs one camera test with a time limit. Asks you first, every time. Compares the numbers with the limits |
| `judge_result.ps1` | Does that comparison. It can read an old result again and starts nothing |
| `FINAL_TESTS.cmd`, `final_tests.ps1` | Guides through the final tests and collects the verdicts in one file. Asks before every camera test |
| `HARDWARE_CHECKLIST.md` | Write your results here |
| `CLAUDE_CODE_SETUP.md` | Setting up Claude Code as an independent tester, after part A |
| `SHA256SUMS.txt` | Checksums of every file |

The scripts write text files with numbers to `results`. They never save, show or send a picture, and leave out your user name and the PC's name.

## Before you start

1. 64-bit Windows. Windows 11 is the main system. Windows 10 works too, but has been tested on one PC only. Install the pending Windows updates first, so the PC does not restart during a test.
2. Copy the kit's ZIP to the PC, for example with a USB stick. Copy the `.sha256` file too.
3. Open **Terminal** or **PowerShell** in that folder, not as administrator, and compare the checksum:

   ```powershell
   (Get-FileHash .\WebcamInterface-TestKit-1.0.0-win64.zip).Hash
   Get-Content .\WebcamInterface-TestKit-1.0.0-win64.zip.sha256
   ```

   Both must show the same characters. Capital letters do not matter.
4. Unpack it to a short path, then go there. All commands below run in this folder:

   ```powershell
   Expand-Archive .\WebcamInterface-TestKit-1.0.0-win64.zip C:\WebcamTest
   cd C:\WebcamTest\WebcamInterface-TestKit-1.0.0-win64
   ```

`-ExecutionPolicy Bypass` in the commands below lets that one script run. It does not change a setting.

## Part A: the clean PC, without a camera

### A1. Write down the PC's state

```powershell
powershell -ExecutionPolicy Bypass -File .\check_pc.ps1
```

**Expected:** `Checksums: OK` and the number of files. `Clean PC: yes` means that no Visual Studio, Qt or CLion was found. If it says `no`, carry on, but the result does not count as a clean test.

Look at the lines for the Visual C++ runtime as well. Another program may have installed it already. Then A4 cannot show what happens without it.

### A2. The viewer

```powershell
Expand-Archive .\packages\WebcamViewer-1.0.0-win64.zip .\unpacked
```

Double-click `webcam_viewer.exe` in `unpacked\WebcamViewer-1.0.0-win64`.

The programs are not signed yet, so Windows may show a warning:

- **"Windows protected your PC":** choose *More info*, then *Run anyway*. Note it in the checklist.
- **Blocked by Smart App Control:** there is no *Run anyway*. **Do not switch Smart App Control off.** On some Windows versions it cannot be switched on again without reinstalling Windows. Stop here and note it. This is an important result.

Then:

1. Choose **Test pattern** and press **Start**. Coloured bars should appear, with about 30 pictures per second in the line at the bottom.
2. Press **Stop**. The picture should go away at once.
3. Press **About**. The notice about Qt should appear.
4. Close the window.

If a message names a missing DLL, write down its exact name. Do not install anything yet.

### A3. Where the viewer's files come from

```powershell
powershell -ExecutionPolicy Bypass -File .\check_viewer.ps1
```

**Expected:** `OK`. Every file came from the package or from Windows. The window opens and closes by itself.

### A4. The SDK

```powershell
Expand-Archive .\packages\WebcamInterface-SDK-1.0.0-win64.zip .\unpacked
.\unpacked\WebcamInterface-SDK-1.0.0-win64\bin\capture_probe.exe
```

This shows the test pattern for 3 seconds, as numbers only.

- **`OK`:** passed.
- **`VCRUNTIME140.dll` or `MSVCP140.dll` is missing:** the SDK does not contain these files, and its README says so. Note the message. This is a known need and not a new fault. **Finish A5 first.** Then install the [Visual C++ Redistributable (x64)](https://aka.ms/vs/17/release/vc_redist.x64.exe) from Microsoft and run A4 again.
- **Any other missing file:** a fault. Note it and stop.

### A5. The diagnostic tools

```powershell
.\diagnostics\capture_probe.exe
```

**Expected:** `OK` at the end, also without the Visual C++ Redistributable.

## Part B: the camera

**For the final tests, double-click `FINAL_TESTS.cmd`.** It shows the plan and then goes through it step by step:

| | Tests | Time |
|---|---|---|
| Windows 11 | H1 to H11 | About an hour, 30 minutes of it for H7 |
| Windows 10 | H2, H4 with H5 once, H8, H11 | About 10 minutes |

Unpack the viewer first (A2). You can skip a step or stop at any time. To go on later, name the tests: `FINAL_TESTS.cmd -Only H7`. The rest of this part explains the single tests.

Connect the camera directly to the PC, not through a hub. Close every other program that uses a camera. `camera_test.ps1` asks you to type `YES` before each start, stops a test that hangs, and checks that its program has ended.

Find the exact name of the camera. This does not turn it on:

```powershell
.\diagnostics\capture_probe.exe --cameras --list
```

The commands below use `USB 2.0 Camera`. Change the name if yours is different.

### B1. The frame rate, first in normal light

```powershell
powershell -ExecutionPolicy Bypass -File .\camera_test.ps1 -Test Rate -Camera "USB 2.0 Camera" -Note "normal room light, USB 3 port"
```

Then point a strong lamp or daylight at the scene in front of the camera, wait 10 seconds, and repeat with `-Note "bright light"`. If you can, repeat once more on a USB 2 port.

| Result | Meaning |
|---|---|
| 15 in normal light, 30 in bright light | The camera lowers its rate for the light |
| 15 everywhere, also on this PC | Most likely the camera itself. Both PCs use Microsoft's driver, so the driver is not fully ruled out |
| 30 on this PC, in the same light | The first PC: its port, its Windows or its driver |

The main PC measured 14.98 fps with this same tool on 2026-12-30.

### B2. Tests H1 to H7

Run them in this order. Add a `-Note` when something is special.

| Test | Command, after `powershell -ExecutionPolicy Bypass -File .\camera_test.ps1 -Camera "USB 2.0 Camera"` | What you do | Time |
|---|---|---|---|
| H1 | `-Test H1` | Nothing | 5 s |
| H2 | `-Test H2` | Nothing | 1 min |
| H3 | `-Test H3`, then `-Test H3Recovery` | Open the Windows **Camera** app first, so it shows the picture. Run H3. Close the app, then run H3Recovery | 1 min |
| H4 and H5 | `-Test H4`, three times | Unplug the camera when asked. Plug it in again **in the same port** when asked. You need not hurry: the time begins when Windows notices the camera | 2 min each |
| H6 | `-Test H6`, then `-Test H6Recovery` | First switch off *Settings > Privacy & security > Camera > Let desktop apps access your camera*. Run H6. Switch it on again, then run H6Recovery | 1 min |
| H7 | `-Test H7` | Leave the PC alone. It must not go to sleep: use it a little, or stay nearby. Do not change the power settings | 30 min |

The last lines of each result compare the numbers with the limits. The frame rate is always judged by itself:

- **H1, H2 and H7** pass only with at least 80 % of the offered rate. At 15 of 30 fps they have not passed, even if everything else is right.
- **H3, H4, H5 and H6** are about errors and recovery. A slow camera does not make them fail. Its rate is still shown.
- **NOT JUDGED** means that a number is missing. That is not a pass.

**How exact H5 is.** Windows reports the USB device first and the camera a moment later. The time begins with the first of the two. A program cannot see the moment the plug goes in, so the short time Windows needs before that is not included. The result also shows the time since the request, which includes your own time. If even that is under 15 seconds, the limit is met without any doubt. Other devices do not disturb the measurement. **UNCERTAIN** means that Windows' notices could not be matched to this camera without doubt, and is not a pass.

### B3. Tests H8 to H11, with the viewer

| Test | What you do | Passes when |
|---|---|---|
| H8 | Choose the camera. Press **Start** and **Stop** ten times | The picture comes and goes each time |
| H9 | Unplug the camera while it runs. Plug it in, press **Refresh**, then **Start** | A clear message, then it works |
| H10 | Look at skin, white, black and a waving hand | Natural, or solved with a setting. Note the setting |
| H11 | Close the window while the camera runs | The window closes. Within 10 seconds `Get-Process webcam_viewer` finds nothing |

This camera needs **Treat as progressive**. If moving edges look like a comb, note it.

The camera has no indicator light, so "light goes off" is **not applicable**. A camera that has one should be checked for it.

## Part C: later

Only when parts A and B are written down:

- `CLAUDE_CODE_SETUP.md`: an independent tester that reads your results.
- H13, building the example with the SDK, needs Visual Studio. It ends the time of this PC as a clean one.

## Taking the results back

Copy `HARDWARE_CHECKLIST.md` and the `results` folder to the main PC. Read the text files first if you want to be sure that nothing private is in them.
