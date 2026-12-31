# Webcam Interface 1.0.0, release candidate 1

> **This is a prerelease.** The ready-made files have not been tried yet on a PC without Visual Studio (test H12). Everything else that was planned for Windows 11 has passed.

A library that reads live webcam video on 64-bit Windows, with a plain C interface, and **Webcam Viewer**, a small window that shows the picture. Pictures stay in memory. Nothing is saved or sent.

## Files

| File | For |
|---|---|
| `WebcamViewer-1.0.0-win64.zip` | Trying your camera. Unpack everything and start `webcam_viewer.exe` |
| `WebcamInterface-SDK-1.0.0-win64.zip` | Using the library in your own program. Begin with its `README.md` |
| `qtbase-everywhere-src-6.12.1.tar.xz` | The source of the Qt version in the viewer. You do not need it to use the viewer |
| `SHA256SUMS.txt` | Checksums |

GitHub adds "Source code" itself. It also holds the experimental Linux version. There is no ready-made Linux package.

## Windows may warn you

**The programs are not signed**, so Windows may show a warning or block them after a download. Compare the checksum first, in PowerShell in your download folder:

```powershell
Get-FileHash .\WebcamViewer-1.0.0-win64.zip
```

It must be the same as in `SHA256SUMS.txt`. Capital letters do not matter. Please do not switch off any protection in Windows for this program.

The SDK needs the [Visual C++ Redistributable (x64)](https://aka.ms/vs/17/release/vc_redist.x64.exe). The viewer brings these files itself.

## Tested

- **Windows 11, 64-bit, is the main system.** On one PC with one real webcam: 30 minutes without a break, 20 starts in a row, unplugging, a camera in use by another program, and a camera blocked in the privacy settings.
- **Windows 10 (Pro 22H2) was tested for compatibility on one PC.** The last short repetition passed. The basic frame rate test (H1) and the 30-minute test (H7) ran there before that and narrowly missed the frame rate limit, with 78.6 to 79.7 % instead of 80 % of the offered rate. They were not repeated.
- **Linux is experimental,** source code only, and was tried with a virtual camera only.

## Known limits

- **Not tested:** a PC without Visual Studio (H12), cameras that send NV12, MJPEG or RGB32, and two cameras at once.
- Only one camera model was tested, a Blackweb BWA22HO004C (640x480, YUY2). It needs *Treat as progressive*. It sent only 15 of 30 pictures per second in some tests, probably in dim light, also without this library.
- After plugging the camera in again, the first picture took 4.4 seconds on the Windows 11 PC, and 0.3 seconds on the Windows 10 PC.
- On Windows 10, keep one capture and start it again and again. A new one for each start should still cost some system handles.
- With AddressSanitizer, a tool that looks for memory errors, no error was found. One of its 161 tests fails as expected, because the tool adds its own DLL.

## Licences

The library and the viewer are in the public domain ([The Unlicense](https://unlicense.org)). The viewer uses Qt 6.12.1 under the LGPL version 3. `NOTICE.txt` and the folder `licenses` in its ZIP hold the details, and Qt's source is offered above.
