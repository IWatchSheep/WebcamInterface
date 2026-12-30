# Webcam Viewer

A small window that shows a camera or the built-in test pattern. It uses only the public C interface of the library and never saves or sends a picture.

- Starting the program or pressing **Refresh** only lists cameras. Only **Start** turns one on.
- The test pattern is chosen at first, never a camera.
- **Stop** removes the picture at once. A picture that is out of date is never shown as live.
- **Colours** and **Brightness range** help when colours look wrong. **Treat as progressive** is for cameras that mark normal video as interlaced by mistake. They take effect at the next start.

## Build it on Windows

1. Install Qt 6.12 for MSVC 2022 64-bit, for example with the [Qt Online Installer](https://www.qt.io/download-qt-installer-oss). Only the base package (qtbase) is needed. It also works with Visual Studio 2026.
2. Tell CMake where it is. For the folder `C:\Qt\6.12.1\msvc2022_64`:

```powershell
$env:WEBCAM_QT_DIR = "C:/Qt/6.12.1/msvc2022_64"
cmake --preset windows-viewer
cmake --build --preset windows-viewer-release
ctest --preset windows-viewer-release
build-viewer\viewer\Release\webcam_viewer.exe
```

The build copies the Qt files the program needs beside it.

**In CLion:** set `WEBCAM_QT_DIR` for your Windows account, or write a `CMakeUserPresets.json` with your folder. CLion reads both preset files. Enable the preset under *Settings > Build > CMake*, then choose `webcam_viewer` and press Run. Git ignores `CMakeUserPresets.json`.

## Build it on Ubuntu

```sh
sudo apt install g++ make cmake pkg-config qt6-base-dev libturbojpeg0-dev
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DWEBCAM_BUILD_VIEWER=ON -DWEBCAM_LINUX_MJPEG=ON
cmake --build build --parallel
build/viewer/webcam_viewer
```

## How it works

| File | What it does |
|---|---|
| `capture_session` | The only file that calls the library, on one background worker. Has no Qt types |
| `main_window` | Buttons, messages and the status line |
| `video_widget` | Draws the newest picture with the right shape, directly from the library's memory |
| `device_list` | Keeps the chosen camera after a refresh, but only if it is certainly the same one |
| `options_panel` | The colour settings |
| `problem_text` | Turns error codes into messages for people who do not program |

- The window thread never waits for the library. The worker keeps only its newest picture, so a slow window skips pictures.
- Closing hides the window at once. The worker gets 1.5 seconds to close the camera and then gives it up with `wc_retire`. The program waits 2 seconds at most, so a stuck camera cannot keep it alive.
- The tests run the real window without showing it, over the real library with fake cameras.

## Qt and its licence

Checked on 2026-12-30 in Qt's own documents, before Qt was installed:

| Question | Answer |
|---|---|
| Version | 6.12.1. [Supported Platforms](https://doc.qt.io/qt-6.12/supported-platforms.html) names Windows 11 with MSVC 2026 and MSVC 2022 |
| Licence | Qt Core, Gui, Widgets and the two plugins `qwindows` and `qmodernwindowsstyle` are offered under LGPL version 3, according to the licence list (SPDX) in the Qt package |
| Duties | [Qt's page about the LGPL](https://www.qt.io/licensing/open-source-lgpl-obligations): licence texts, a visible notice, access to the source of exactly this version, and Qt files that the user can replace |

The viewer ZIP meets them this way: Qt stays in separate DLLs, and `NOTICE.txt` and the folder `licenses` hold the notice, the texts and the link to the source. **Before a ZIP is published,** its publisher should make sure the source stays available, for example by offering `qtbase-everywhere-src-6.12.1.tar.xz` next to it. This is a reading of the documents, not legal advice.

The library itself never needs Qt.
