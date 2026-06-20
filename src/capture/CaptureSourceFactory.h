// ---------------------------------------------------------------------------
// CaptureSourceFactory — runtime selection of the capture backend.
//
// Order:
//   1. WGC if GraphicsCaptureSession::IsSupported() returns true
//      (Win10 1903+; supports per-window capture; lower CPU overhead).
//   2. DXGI Desktop Duplication otherwise.
//
// The selection happens once at App start so subsystems below it can treat
// the returned ICaptureSource as opaque.
// ---------------------------------------------------------------------------

#pragma once

#include "ICaptureSource.h"

#include <memory>

namespace steiger
{

class D3D11Context;

enum class CapturePreference : std::uint8_t
{
    Auto,    // try WGC, fall back to DXGI
    ForceWgc,
    ForceDxgi,
};

[[nodiscard]] std::unique_ptr<ICaptureSource>
createCaptureSource(D3D11Context& ctx, CapturePreference pref = CapturePreference::Auto);

} // namespace steiger
