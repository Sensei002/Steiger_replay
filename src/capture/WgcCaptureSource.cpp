// ---------------------------------------------------------------------------
// WgcCaptureSource.cpp
//
// Notes on implementation choices:
//
//   * CreateFreeThreaded — the alternative (Create) marshals callbacks to
//     a DispatcherQueue, which would force us to pump messages on a
//     dedicated thread. FreeThreaded fires directly on the WGC worker —
//     fewer context switches, lower latency.
//
//   * BGRA8 surface format — required by FramePool; matches our pool.
//
//   * IsBorderRequired(false) — silences the yellow capture border on
//     Win11. The call is wrapped in a try because the property is only
//     available on Windows 11 22H2+; older systems ignore the request.
//
//   * IsCursorCaptureEnabled — toggled per Config; the user can disable
//     it to avoid the in-game cursor appearing twice in saved clips.
//
//   * FPS clamping — done with QPC inside onFrameArrived rather than via
//     a timer. WGC has no native rate control; without clamping a game
//     running at 240 Hz would saturate the encoder with redundant frames.
//
//   * Resize handling — when the captured surface's ContentSize changes
//     (window resized, monitor mode change), Recreate the FramePool with
//     a fresh size and rebuild the texture pool to match. The encoder
//     receives a "size changed" signal in Phase 4.
// ---------------------------------------------------------------------------

#include "WgcCaptureSource.h"

#include "../platform/D3D11Context.h"
#include "../platform/WindowsUtils.h"

#include <d3d11.h>
#include <dxgi.h>

#include <Windows.Graphics.Capture.Interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>

#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Metadata.h>
#include <winrt/Windows.Graphics.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>

namespace wgc   = winrt::Windows::Graphics::Capture;
namespace wgdx  = winrt::Windows::Graphics::DirectX;
namespace wgdx11 = winrt::Windows::Graphics::DirectX::Direct3D11;

namespace steiger
{

// ---------------------------------------------------------------------------
// PImpl
// ---------------------------------------------------------------------------
struct WgcCaptureSource::Impl
{
    FrameSink sink;
    ErrorSink errorSink;
    std::atomic<bool> errorReported{false};
    TexturePool pool;

    wgc::GraphicsCaptureItem        item       {nullptr};
    wgdx11::IDirect3DDevice         winrtDev   {nullptr};
    wgc::Direct3D11CaptureFramePool framePool  {nullptr};
    wgc::GraphicsCaptureSession     session    {nullptr};
    winrt::event_token              frameToken {};

    std::atomic<bool>          running {false};
    std::atomic<bool>          paused  {false};
    std::atomic<std::uint64_t> sequence{0};

    std::uint32_t targetFps = 60;
    std::int64_t  qpcPerFrame = 0;
    std::int64_t  lastEmitQpc = 0;

    std::uint32_t requestedW = 0;
    std::uint32_t requestedH = 0;

    std::mutex resizeMutex;

    Impl() = default;
};

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------
namespace
{
[[nodiscard]] wgdx11::IDirect3DDevice makeWinRtDevice(ID3D11Device* device)
{
    Microsoft::WRL::ComPtr<IDXGIDevice> dxgi;
    if (FAILED(device->QueryInterface(IID_PPV_ARGS(dxgi.GetAddressOf()))))
        return nullptr;

    winrt::com_ptr<::IInspectable> inspectable;
    if (FAILED(::CreateDirect3D11DeviceFromDXGIDevice(dxgi.Get(), inspectable.put())))
        return nullptr;

    return inspectable.as<wgdx11::IDirect3DDevice>();
}

[[nodiscard]] Microsoft::WRL::ComPtr<ID3D11Texture2D>
surfaceToTexture(const wgdx11::IDirect3DSurface& surface)
{
    auto access = surface.as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
    Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
    if (access)
        access->GetInterface(IID_PPV_ARGS(tex.GetAddressOf()));
    return tex;
}
} // namespace

// ---------------------------------------------------------------------------
// Static probe
// ---------------------------------------------------------------------------
bool WgcCaptureSource::isSupportedOnThisSystem() noexcept
{
    try
    {
        return wgc::GraphicsCaptureSession::IsSupported();
    }
    catch (...)
    {
        return false;
    }
}

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------
WgcCaptureSource::WgcCaptureSource(D3D11Context& ctx) noexcept
    : impl_(std::make_unique<Impl>())
    , ctx_(ctx)
{}

WgcCaptureSource::~WgcCaptureSource() { stop(); }

Result<void, CaptureError>
WgcCaptureSource::start(const CaptureConfig& cfg, FrameSink sink)
{
    if (!isSupportedOnThisSystem())
        return Result<void, CaptureError>::err(CaptureError::NotSupportedOnThisSystem);

    if (impl_->running.load(std::memory_order_acquire))
        return Result<void, CaptureError>::ok();

    impl_->sink        = std::move(sink);
    impl_->targetFps   = cfg.targetFrameRate ? cfg.targetFrameRate : 60;
    impl_->qpcPerFrame = win::qpcFrequency() / impl_->targetFps;
    impl_->lastEmitQpc = 0;
    impl_->sequence.store(0, std::memory_order_relaxed);
    impl_->paused.store(false, std::memory_order_relaxed);

    // -------------------------------------------------------------------
    // Build the WinRT D3D device wrapper.
    // -------------------------------------------------------------------
    impl_->winrtDev = makeWinRtDevice(ctx_.device());
    if (!impl_->winrtDev)
        return Result<void, CaptureError>::err(CaptureError::InternalFailure);

    // -------------------------------------------------------------------
    // GraphicsCaptureItem from HWND or HMONITOR.
    // -------------------------------------------------------------------
    auto interopFactory = winrt::get_activation_factory<wgc::GraphicsCaptureItem,
                                                         ::IGraphicsCaptureItemInterop>();
    try
    {
        if (cfg.targetIsWindow)
        {
            winrt::check_hresult(interopFactory->CreateForWindow(
                reinterpret_cast<HWND>(cfg.window.hwnd),
                winrt::guid_of<wgc::GraphicsCaptureItem>(),
                winrt::put_abi(impl_->item)));
        }
        else
        {
            const HMONITOR hmon = cfg.monitor.hmonitor
                ? reinterpret_cast<HMONITOR>(cfg.monitor.hmonitor)
                : win::monitorForWindowOrPrimary(nullptr);

            winrt::check_hresult(interopFactory->CreateForMonitor(
                hmon,
                winrt::guid_of<wgc::GraphicsCaptureItem>(),
                winrt::put_abi(impl_->item)));
        }
    }
    catch (const winrt::hresult_error& e)
    {
        const auto hr = e.code().value;
        if (hr == E_ACCESSDENIED) return Result<void, CaptureError>::err(CaptureError::AccessDenied);
        if (hr == E_INVALIDARG)   return Result<void, CaptureError>::err(CaptureError::TargetUnavailable);
        return Result<void, CaptureError>::err(CaptureError::InternalFailure);
    }

    const auto contentSize = impl_->item.Size();
    impl_->requestedW = static_cast<std::uint32_t>(contentSize.Width  > 0 ? contentSize.Width  : cfg.targetWidth);
    impl_->requestedH = static_cast<std::uint32_t>(contentSize.Height > 0 ? contentSize.Height : cfg.targetHeight);

    if (!impl_->pool.initialize(ctx_.device(),
                                impl_->requestedW, impl_->requestedH,
                                DXGI_FORMAT_B8G8R8A8_UNORM, /*count=*/4))
    {
        return Result<void, CaptureError>::err(CaptureError::OutOfResources);
    }

    // -------------------------------------------------------------------
    // FramePool + session.
    // -------------------------------------------------------------------
    try
    {
        impl_->framePool = wgc::Direct3D11CaptureFramePool::CreateFreeThreaded(
            impl_->winrtDev,
            wgdx::DirectXPixelFormat::B8G8R8A8UIntNormalized,
            /*numberOfBuffers=*/ 2,
            { static_cast<std::int32_t>(impl_->requestedW),
              static_cast<std::int32_t>(impl_->requestedH) });

        impl_->frameToken = impl_->framePool.FrameArrived(
            [this](const wgc::Direct3D11CaptureFramePool&,
                   const winrt::Windows::Foundation::IInspectable&)
            {
                onFrameArrived();
            });

        impl_->session = impl_->framePool.CreateCaptureSession(impl_->item);
        impl_->session.IsCursorCaptureEnabled(cfg.includeCursor);

        // Win11 22H2+: hide the yellow capture border. Older systems throw.
        if (winrt::Windows::Foundation::Metadata::ApiInformation::IsPropertyPresent(
                L"Windows.Graphics.Capture.GraphicsCaptureSession", L"IsBorderRequired"))
        {
            impl_->session.IsBorderRequired(false);
        }

        impl_->session.StartCapture();
    }
    catch (const winrt::hresult_error&)
    {
        stop();
        return Result<void, CaptureError>::err(CaptureError::InternalFailure);
    }

    impl_->running.store(true, std::memory_order_release);
    return Result<void, CaptureError>::ok();
}

void WgcCaptureSource::stop() noexcept
{
    if (!impl_->running.exchange(false, std::memory_order_acq_rel))
        return;

    try
    {
        if (impl_->framePool && impl_->frameToken)
            impl_->framePool.FrameArrived(impl_->frameToken);
        impl_->frameToken = {};

        if (impl_->session) impl_->session.Close();
        if (impl_->framePool) impl_->framePool.Close();
    }
    catch (...) { /* tearing down — swallow */ }

    impl_->session   = nullptr;
    impl_->framePool = nullptr;
    impl_->item      = nullptr;
    impl_->winrtDev  = nullptr;
    impl_->sink      = {};
    impl_->pool.shutdown();
}

void WgcCaptureSource::pause()  noexcept { impl_->paused.store(true,  std::memory_order_relaxed); }
void WgcCaptureSource::resume() noexcept { impl_->paused.store(false, std::memory_order_relaxed); }

void WgcCaptureSource::setErrorSink(ErrorSink s) noexcept
{
    impl_->errorSink = std::move(s);
}

bool WgcCaptureSource::isRunning() const noexcept
{
    return impl_->running.load(std::memory_order_acquire);
}

// ---------------------------------------------------------------------------
// Frame callback (runs on WGC worker thread)
// ---------------------------------------------------------------------------
void WgcCaptureSource::onFrameArrived() noexcept
{
    if (!impl_->running.load(std::memory_order_acquire))
        return;

    wgc::Direct3D11CaptureFrame frame{nullptr};
    try
    {
        frame = impl_->framePool.TryGetNextFrame();
    }
    catch (...) { return; }

    if (!frame)
        return;

    if (impl_->paused.load(std::memory_order_relaxed))
        return;

    // ---------------------------------------------------------------
    // Handle content-size changes (window resized, monitor mode change).
    // ---------------------------------------------------------------
    const auto contentSize = frame.ContentSize();
    const auto cw = static_cast<std::uint32_t>(contentSize.Width);
    const auto ch = static_cast<std::uint32_t>(contentSize.Height);
    if (cw != impl_->requestedW || ch != impl_->requestedH)
    {
        std::lock_guard lock(impl_->resizeMutex);
        if (cw != impl_->requestedW || ch != impl_->requestedH)
        {
            try
            {
                impl_->framePool.Recreate(
                    impl_->winrtDev,
                    wgdx::DirectXPixelFormat::B8G8R8A8UIntNormalized,
                    2,
                    contentSize);
            }
            catch (...) { return; }

            impl_->pool.initialize(ctx_.device(), cw, ch,
                                   DXGI_FORMAT_B8G8R8A8_UNORM, 4);
            impl_->requestedW = cw;
            impl_->requestedH = ch;
            // Drop the first post-resize frame — its texture is from the old
            // pool config and isn't worth a special copy path.
            return;
        }
    }

    // ---------------------------------------------------------------
    // FPS clamp.
    // ---------------------------------------------------------------
    const std::int64_t now = win::qpcNow();
    if (impl_->lastEmitQpc != 0 && (now - impl_->lastEmitQpc) < impl_->qpcPerFrame)
        return;
    impl_->lastEmitQpc = now;

    // ---------------------------------------------------------------
    // Acquire a pool slot and copy the WGC surface into it.
    // ---------------------------------------------------------------
    auto pooled = impl_->pool.acquire();
    if (!pooled)
        return; // encoder/buffer back-pressure — drop this frame

    auto src = surfaceToTexture(frame.Surface());
    if (!src)
        return; // pooled goes out of scope → slot returns automatically

    ctx_.context()->CopyResource(pooled->texture.Get(), src.Get());

    // Cheap device-removal probe — GetDeviceRemovedReason is constant-time
    // and lets us escalate to the App supervisor instead of silently
    // streaming corrupt frames.
    if (const HRESULT removed = ctx_.device()->GetDeviceRemovedReason();
        removed != S_OK)
    {
        if (!impl_->errorReported.exchange(true) && impl_->errorSink)
            impl_->errorSink(CaptureError::DeviceLost);
        impl_->running.store(false, std::memory_order_release);
        return;
    }

    pooled->timestamp100ns = frame.SystemRelativeTime().count();
    pooled->sequence       = impl_->sequence.fetch_add(1, std::memory_order_relaxed);
    pooled->width          = cw;
    pooled->height         = ch;

    if (impl_->sink)
        impl_->sink(std::move(*pooled));
}

} // namespace steiger
