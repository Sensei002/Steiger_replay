// ---------------------------------------------------------------------------
// DxgiCaptureSource — Desktop Duplication fallback.
//
// Used when WGC is unavailable (Win10 < 1903 in rare images, or specific
// remote-session configurations where WGC is blocked).
//
// Pull-based: runs a dedicated worker thread that calls
// IDXGIOutputDuplication::AcquireNextFrame in a loop. The thread sleeps
// inside the API; we don't busy-wait.
//
// Limitations vs. WGC:
//   * Monitor-only — cannot target a single window.
//   * Captures the full composited desktop including overlays.
//   * On systems with multiple monitors, captures one output at a time.
// ---------------------------------------------------------------------------

#pragma once

#include "ICaptureSource.h"
#include "TexturePool.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <thread>
#include <wrl/client.h>

struct IDXGIOutputDuplication;

namespace steiger
{

class D3D11Context;

class DxgiCaptureSource final : public ICaptureSource
{
public:
    explicit DxgiCaptureSource(D3D11Context& ctx) noexcept;
    ~DxgiCaptureSource() override;

    DxgiCaptureSource(const DxgiCaptureSource&)            = delete;
    DxgiCaptureSource& operator=(const DxgiCaptureSource&) = delete;

    Result<void, CaptureError> start(const CaptureConfig& cfg, FrameSink sink) override;
    void                       stop()  noexcept override;
    void                       pause() noexcept override;
    void                       resume() noexcept override;
    [[nodiscard]] bool         isRunning() const noexcept override;
    void                       setErrorSink(ErrorSink s) noexcept override
    {
        errorSink_ = std::move(s);
    }

private:
    Result<void, CaptureError> recreateDuplication(std::uint64_t hmonitor);
    void                        workerLoop() noexcept;

    D3D11Context& ctx_;

    FrameSink   sink_;
    ErrorSink   errorSink_;
    std::atomic<bool> errorReported_{false};
    TexturePool pool_;

    Microsoft::WRL::ComPtr<IDXGIOutputDuplication> duplication_;
    std::uint64_t targetMonitor_ = 0;
    std::uint32_t outW_ = 0;
    std::uint32_t outH_ = 0;

    std::atomic<bool>          running_{false};
    std::atomic<bool>          paused_ {false};
    std::atomic<std::uint64_t> sequence_{0};

    std::uint32_t targetFps_  = 60;
    std::int64_t  qpcPerFrame_ = 0;
    std::int64_t  lastEmitQpc_ = 0;

    std::thread worker_;
};

} // namespace steiger
