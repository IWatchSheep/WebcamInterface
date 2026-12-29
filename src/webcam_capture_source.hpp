#pragma once

#include "webcam_interface/capture_source.hpp"
#include "webcam_interface/windows_backend.hpp"

#include <memory>

namespace webcam_interface {

// Adapts one CaptureService to ICaptureSource. Tests pass their own platform.
[[nodiscard]] std::unique_ptr<ICaptureSource> make_service_source(
    SourceKind kind, std::shared_ptr<windows::BackendPlatform> platform);

} // namespace webcam_interface
