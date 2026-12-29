#pragma once

#include "capture_runtime.hpp"

namespace webcam_interface {

// The one runtime behind the C interface. Tests link their own version with fake sources.
[[nodiscard]] CaptureRuntime& process_runtime();

} // namespace webcam_interface
