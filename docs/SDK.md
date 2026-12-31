# Webcam Interface SDK

Everything a program needs to use the library. It reads live webcam video on 64-bit Windows and gives you plain RGBA pictures through a C interface. Windows 11 is the main system. Windows 10 (Pro 22H2) was tested on one PC. Linux is experimental.

| Folder | Contents |
|---|---|
| `bin` | `webcam_interface.dll`, and `capture_probe.exe` to test it |
| `lib` | `webcam_interface.lib` for the linker |
| `include` | `webcam_interface/capture_api.h` with the rules for every function |
| `cmake` | Files for `find_package` |

On Linux, `lib` holds `libwebcam_interface.so` and the CMake files. That SDK was built on Ubuntu 26.04, reads YUY2, NV12 and RGB32 cameras, and has been tested with a virtual camera only.

## On Windows

The DLL needs the Microsoft Visual C++ runtime. If Windows reports a missing `VCRUNTIME140.dll` or `MSVCP140.dll`, install the [Visual C++ Redistributable (x64)](https://aka.ms/vs/17/release/vc_redist.x64.exe).

## Try it

```powershell
bin\capture_probe.exe
```

On Linux, it is `bin/capture_probe`. This runs the built-in test pattern for 3 seconds and uses no camera. It ends with `OK`.

## Use it with CMake

```cmake
find_package(WebcamInterface 1.0 CONFIG REQUIRED)
target_link_libraries(my_program PRIVATE WebcamInterface::webcam_interface)

# Puts the DLL beside your program. Only for Windows. Needs CMake 3.21.
add_custom_command(TARGET my_program POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_RUNTIME_DLLS:my_program> $<TARGET_FILE_DIR:my_program>
    COMMAND_EXPAND_LISTS)
```

Configure your project with `-DCMAKE_PREFIX_PATH=<folder of this SDK>`. The folder can be anywhere.

Without CMake, add `include` to the include folders, link `lib/webcam_interface.lib`, and put the DLL beside your program.

## Starting a camera again and again

Keep one `wc_capture` and call `wc_start` and `wc_stop` on it as often as you like. On Windows 10, creating a new one for every start should still cost a few system handles each time.

## What stays the same

- The version of the interface is `WC_ABI_VERSION`. It is separate from the version of the SDK. SDK 1.0 has interface 1.1.
- Later 1.x versions keep every function, every value and every published struct size. They may only add functions, values, and fields at the end of a struct.
- A program made for an earlier 1.x interface works with a newer DLL without building it again.
- Treat a value you do not know as "unknown", not as an error.
- `wc_device.identity` recognises a camera again, as far as `identity_kind` says. Most cameras are recognised by model and port only. Let the user press a button before you turn on a camera that was found this way.

## Privacy

A camera is turned on only by `wc_start`. Pictures stay in memory. The library does not save or send anything and does not use the microphone.

## Licence

Public domain, see `LICENSE`.
