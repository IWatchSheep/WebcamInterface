#include "problem_text.hpp"

namespace viewer {
namespace {

enum class Cause { other, access_denied, in_use, interlaced };

[[nodiscard]] Cause cause(const Problem& problem) {
    if (problem.native_code == -13 || problem.native_code == -1) { // Linux: -EACCES and -EPERM
        return Cause::access_denied;
    }
    if (problem.native_code == -16) { // Linux: -EBUSY
        return Cause::in_use;
    }
    switch (static_cast<std::uint32_t>(problem.native_code)) {
    case 0x80070005U: // E_ACCESSDENIED
        return Cause::access_denied;
    case 0x80070020U: // ERROR_SHARING_VIOLATION
    case 0x800700AAU: // ERROR_BUSY
    case 0xC00D3704U: // MF_E_HW_MFT_FAILED_START_STREAMING
    case 0xC00D3EA3U: // MF_E_VIDEO_RECORDING_DEVICE_PREEMPTED
        return Cause::in_use;
    default:
        return problem.message.find("assume progressive") != std::string::npos ? Cause::interlaced : Cause::other;
    }
}

} // namespace

ProblemText explain(const Problem& problem) {
    if (problem.code == WC_OK) {
        return {};
    }
    if (problem.code == WC_ERROR_SOURCE_LOST) {
        return {"The camera was disconnected.", "Plug it in again, press Refresh, and then Start."};
    }
    if (problem.code == WC_ERROR_RESTART_REQUIRED) {
        return {"Cameras cannot be used any more.", "Close this program and open it again."};
    }
    if (problem.code == WC_ERROR_STALE_SELECTION) {
        return {"This device is no longer available.", "Press Refresh and choose a device again."};
    }
    if (problem.code == WC_ERROR_OUT_OF_MEMORY) {
        return {"There is not enough memory.", "Close other programs and try again."};
    }
    switch (cause(problem)) {
    case Cause::access_denied:
#ifdef _WIN32
        return {"Windows does not allow this program to use the camera.",
            "Open Windows Settings, Privacy & security, Camera, and allow desktop apps to use it."};
#else
        return {"This user may not use the camera.",
            "Add the user to the group \"video\", log out and log in again."};
#endif
    case Cause::in_use:
        return {"The camera could not start. Another program may be using it.",
            "Close other programs that use the camera, and press Start again."};
    case Cause::interlaced:
        return {"The camera marks its video as interlaced.",
            "Many cameras do this by mistake. Switch on \"Treat as progressive\" and press Start again."};
    case Cause::other: break;
    }
    if (problem.code == WC_ERROR_BUSY) {
        return {"The camera is still busy.", "Wait a moment and try again."};
    }
    return {"The camera stopped working or could not start.",
        "Close other programs that use it, plug it in again, or try another camera."};
}

} // namespace viewer
