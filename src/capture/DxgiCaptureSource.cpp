// ---------------------------------------------------------------------------
// DxgiCaptureSource.cpp
//
// AcquireNextFrame contract recap:
//   * Returns S_OK with a new frame, or DXGI_ERROR_WAIT_TIMEOUT if the
//     desktop hasn't changed within the timeout (we use a short 16 ms wait
//     so we still notice stop() promptly).
//   * Returns DXGI_ERROR_ACCESS_LOST if the duplication needs to be torn
//     down and recreated — happens on display mode changes, UAC prompts,
//     and most fullscreen transitions.
//   * Must be paired with ReleaseFrame() — leaks crash subsequent calls.
//
// We never call MapDesktopSurface (which would CPU-copy the image). The
// desktop texture is GPU-side; we blit it into a pool texture and hand it
// to the encoder, identical to the WGC path.
// ---------------------------------------------------------------------------

#include "DxgiCaptureSource.h"

#include "../core/ThreadName.h"
#include "../platform/D3D11Context.h"
#include "../platform/WindowsUtils.h"

#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

namespace steiger
{

namespace
{
[[nodiscard]] Microsoft::WRL::ComPtr<IDXGIOutput1>
findOutputForMonitor(IDXGIAdapter1* adapter, HMONITOR hmon) noexcept
{
    using Microsoft::WRL::ComPtr;

    for (UINT i = 0; ; ++i)
    {
        ComPtr<IDXGIOutput> output;
        if (adapter->EnumOutputs(i, output.GetAddressOf()) == DXGI_ERROR_NOT_FOUND)
            break;

        DXGI_OUTPUT_DESC desc{};
        if (FAILED(output->GetDesc(&desc)))
            continue;
        if (desc.Monitor != hmon)
            continue;

        ComPtr<IDXGIOutput1> output1;
        if (SUCCEEDED(output.As(&output1)))
            return output1;
    }
    return nullptr;
}
} // namespace

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------
DxgiCaptureSource::DxgiCaptureSource(D3D11Context& ctx) noexcept : ctx_(ctx) {}

DxgiCaptureSource::~DxgiCaptureSource() { stop(); }

Result<void, CaptureError>
DxgiCaptureSource::start(const CaptureConfig& cfg, FrameSink sink)
{
    if (running_.load(std::memory_order_acquire))
        return Result<void, CaptureError>::ok();

    if (cfg.targetIsWindow)
    {
        // DXGI Desktop Duplication only supports per-output capture.
        // Fall back to the monitor that contains the requested window.
        const HMONITOR hmon = win::monitorForWindowOrPrimary(
            reinterpret_cast<HWND>(cfg.window.hwnd));
        targetMonitor_ = reinterpret_cast<std::uint64_t>(hmon);
    }
    else
    {
        targetMonitor_ = cfg.monitor.hmonitor
            ? cfg.monitor.hmonitor
            : reinterpret_cast<std::uint64_t>(win::monitorForWindowOrPrimary(nullptr));
    }

    sink_         = std::move(sink);
    targetFps_    = cfg.targetFrameRate ? cfg.targetFrameRate : 60;
    qpcPerFrame_  = win::qpcFrequency() / targetFps_;
    lastEmitQpc_  = 0;
    sequence_.store(0, std::memory_order_relaxed);
    paused_.store(false, std::memory_order_relaxed);

    auto rc = recreateDuplication(targetMonitor_);
    if (rc.isErr())
    {
        sink_ = {};
        return rc;
    }

    if (!pool_.initialize(ctx_.device(), outW_, outH_,
                          DXGI_FORMAT_B8G8R8A8_UNORM, /*count=*/4))
    {
        duplication_.Reset();
        sink_ = {};
        return Result<void, CaptureError>::err(CaptureError::OutOfResources);
    }

    running_.store(true, std::memory_order_release);
    worker_ = std::thread([this]() {
        win::setCurrentThreadName(L"STEiGER.Capture.DXGI");
        workerLoop();
    });

    return Result<void, CaptureError>::ok();
}

void DxgiCaptureSource::stop() noexcept
{
    if (!running_.exchange(false, std::memory_order_acq_rel))
        return;

    if (worker_.joinable())
        worker_.join();

    duplication_.Reset();
    pool_.shutdown();
    sink_ = {};
}

void DxgiCaptureSource::pause()  noexcept { paused_.store(true,  std::memory_order_relaxed); }
void DxgiCaptureSource::resume() noexcept { paused_.store(false, std::memory_order_relaxed); }

bool DxgiCaptureSource::isRunning() const noexcept
{
    return running_.load(std::memory_order_acquire);
}

// ---------------------------------------------------------------------------
// Duplication (re)creation
// ---------------------------------------------------------------------------
Result<void, CaptureError>
DxgiCaptureSource::recreateDuplication(std::uint64_t hmonitor)
{
    using Microsoft::WRL::ComPtr;

    duplication_.Reset();

    auto output = findOutputForMonitor(ctx_.adapter(), reinterpret_cast<HMONITOR>(hmonitor));
    if (!output)
        return Result<void, CaptureError>::err(CaptureError::TargetUnavailable);

    DXGI_OUTPUT_DESC desc{};
    output->GetDesc(&desc);
    outW_ = static_cast<std::uint32_t>(desc.DesktopCoordinates.right  - desc.DesktopCoordinates.left);
    outH_ = static_cast<std::uint32_t>(desc.DesktopCoordinates.bottom - desc.DesktopCoordinates.top);

    HRESULT hr = output->DuplicateOutput(ctx_.device(), duplication_.GetAddressOf());
    if (FAILED(hr))
    {
        if (hr == E_ACCESSDENIED) return Result<void, CaptureError>::err(CaptureError::AccessDenied);
        if (hr == DXGI_ERROR_UNSUPPORTED) return Result<void, CaptureError>::err(CaptureError::NotSupportedOnThisSystem);
        return Result<void, CaptureError>::err(CaptureError::InternalFailure);
    }

    return Result<void, CaptureError>::ok();
}

// ---------------------------------------------------------------------------
// Worker loop
// ---------------------------------------------------------------------------
void DxgiCaptureSource::workerLoop() noexcept
{
    using Microsoft::WRL::ComPtr;

    while (running_.load(std::memory_order_acquire))
    {
        if (paused_.load(std::memory_order_relaxed))
        {
            ::Sleep(8);
            continue;
        }

        DXGI_OUTDUPL_FRAME_INFO info{};
        ComPtr<IDXGIResource> resource;
        const HRESULT hr = duplication_->AcquireNextFrame(/*timeout_ms=*/16, &info, resource.GetAddressOf());

        if (hr == DXGI_ERROR_WAIT_TIMEOUT)
            continue;

        if (hr == DXGI_ERROR_ACCESS_LOST)
        {
            // Common on fullscreen entry/exit. Recreate; brief drop is fine.
            duplication_.Reset();
            bool recovered = false;
            for (int attempt = 0; attempt < 30 && running_.load(); ++attempt)
            {
                if (recreateDuplication(targetMonitor_).isOk())
                {
                    recovered = true;
                    break;
                }
                ::Sleep(50);
            }
            if (!recovered && running_.load())
            {
                // Sustained ACCESS_LOST is almost always a device reset on a
                // shared adapter — escalate to the App's recovery supervisor.
                if (!errorReported_.exchange(true) && errorSink_)
                    errorSink_(CaptureError::DeviceLost);
                running_.store(false, std::memory_order_release);
                break;
            }
            continue;
        }

        if (FAILED(hr))
        {
            // DXGI_ERROR_DEVICE_REMOVED / RESET / DRIVER_INTERNAL_ERROR — all
            // require the App to tear down the D3D context. Signal once.
            const bool deviceFault =
                (hr == DXGI_ERROR_DEVICE_REMOVED)
                || (hr == DXGI_ERROR_DEVICE_RESET)
                || (hr == DXGI_ERROR_DRIVER_INTERNAL_ERROR);
            if (!errorReported_.exchange(true) && errorSink_)
                errorSink_(deviceFault ? CaptureError::DeviceLost
                                        : CaptureError::InternalFailure);
            running_.store(false, std::memory_order_release);
            break;
        }

        // Some "frames" are only cursor moves with no pixel update; skip those.
        if (info.AccumulatedFrames == 0 || info.LastPresentTime.QuadPart == 0)
        {
            duplication_->ReleaseFrame();
            continue;
        }

        // FPS clamp.
        const std::int64_t now = win::qpcNow();
        if (lastEmitQpc_ != 0 && (now - lastEmitQpc_) < qpcPerFrame_)
        {
            duplication_->ReleaseFrame();
            continue;
        }
        lastEmitQpc_ = now;

        ComPtr<ID3D11Texture2D> desktopTex;
        if (FAILED(resource.As(&desktopTex)))
        {
            duplication_->ReleaseFrame();
            continue;
        }

        auto pooled = pool_.acquire();
        if (!pooled)
        {
            duplication_->ReleaseFrame();
            continue;
        }

        ctx_.context()->CopyResource(pooled->texture.Get(), desktopTex.Get());

        pooled->timestamp100ns = win::qpcToHns(info.LastPresentTime.QuadPart);
        pooled->sequence       = sequence_.fetch_add(1, std::memory_order_relaxed);
        pooled->width          = outW_;
        pooled->height         = outH_;

        // Release the desktop frame BEFORE invoking the sink; otherwise a slow
        // sink would starve subsequent AcquireNextFrame calls.
        duplication_->ReleaseFrame();

        if (sink_)
            sink_(std::move(*pooled));
    }
}

} // namespace steiger
