// ---------------------------------------------------------------------------
// WgcCaptureSource — Windows Graphics Capture implementation.
//
// Push-based: WGC fires Direct3D11CaptureFramePool::FrameArrived on its own
// worker thread whenever the target's contents change. We acquire a pool
// texture, blit the WGC surface into it on the GPU, and hand the resulting
// CaptureFrame to the sink (encoder).
//
// Why WGC is preferred over DXGI Duplication on the target hardware:
//   * Per-window capture — game's swapchain only, no other windows or HUDs.
//   * No GDI compositing overhead in fullscreen-windowed games.
//   * Driver-assisted on NVIDIA — measurably lower CPU than DXGI duplication.
//
// Pacing: WGC delivers frames at the target's present rate. We clamp to the
// configured target FPS using QPC — if the game runs at 144 we still only
// emit at 60. Below-target rates pass through unmodified.
// ---------------------------------------------------------------------------

#pragma once

#include "ICaptureSource.h"
#include "TexturePool.h"

#include <atomic>
#include <cstdint>
#include <mutex>

namespace steiger
{

class D3D11Context;

class WgcCaptureSource final : public ICaptureSource
{
public:
    explicit WgcCaptureSource(D3D11Context& ctx) noexcept;
    ~WgcCaptureSource() override;

    WgcCaptureSource(const WgcCaptureSource&)            = delete;
    WgcCaptureSource& operator=(const WgcCaptureSource&) = delete;

    Result<void, CaptureError> start(const CaptureConfig& cfg, FrameSink sink) override;
    void                       stop()  noexcept override;
    void                       pause() noexcept override;
    void                       resume() noexcept override;
    [[nodiscard]] bool         isRunning() const noexcept override;
    void                       setErrorSink(ErrorSink s) noexcept override;

    // Static probe — returns true on Win10 1903+ where the runtime APIs exist.
    [[nodiscard]] static bool isSupportedOnThisSystem() noexcept;

private:
    // PImpl keeps every WinRT header out of this file so subsystems that
    // only need ICaptureSource don't pay the C++/WinRT compile cost.
    struct Impl;
    std::unique_ptr<Impl> impl_;

    D3D11Context& ctx_;

    // FrameArrived callback — defined in the .cpp where the WinRT types
    // are visible. Declared here so the lambda inside start() can call it.
    void onFrameArrived() noexcept;
};

} // namespace steiger
