// ---------------------------------------------------------------------------
// ICaptureSource — abstract source of GPU frames.
//
// Two implementations are planned (Phase 2):
//   * WgcCaptureSource    — Windows Graphics Capture (preferred; lowest CPU).
//   * DxgiCaptureSource   — Desktop Duplication (fallback for older
//                            display configurations / multi-GPU laptops).
//
// The source pushes frames into a sink callback rather than blocking, so
// the encoder thread never has to poll. Pacing is driven by the source's
// own present-event signal.
// ---------------------------------------------------------------------------

#pragma once

#include "CaptureFrame.h"
#include "../core/Result.h"

#include <cstdint>
#include <functional>

namespace steiger
{

enum class CaptureError : std::uint8_t
{
    None,
    NotSupportedOnThisSystem,
    TargetUnavailable,        // selected display/window vanished
    DeviceLost,               // GPU device was reset — caller must recreate
    AccessDenied,             // UWP / protected window
    OutOfResources,           // texture pool / WGC frame pool exhausted
    InternalFailure,
};

struct CaptureTargetMonitor
{
    // Logical monitor handle (HMONITOR). 0 = primary.
    std::uint64_t hmonitor = 0;
};

struct CaptureTargetWindow
{
    // HWND of the foreground game window. WGC supports per-window capture
    // without cursor of other apps in the same desktop.
    std::uint64_t hwnd = 0;
};

struct CaptureConfig
{
    std::uint32_t targetWidth      = 1920;
    std::uint32_t targetHeight     = 1080;
    std::uint32_t targetFrameRate  = 60;
    bool          includeCursor    = true;

    // Exactly one target is active.
    CaptureTargetMonitor monitor{};
    CaptureTargetWindow  window{};
    bool                 targetIsWindow = false;
};

class ICaptureSource
{
public:
    // Sink is invoked on the source's internal worker thread. The callback
    // must be cheap — copy the CaptureFrame into the buffer/encoder queue
    // and return. The frame is reclaimed by the source's texture pool when
    // the CaptureFrame goes out of scope at the call site.
    using FrameSink = std::function<void(CaptureFrame&&)>;

    // Optional asynchronous error notification. Called from the source's
    // internal threads when an unrecoverable condition is detected
    // (typically DeviceLost on driver reset / GPU TDR). The implementation
    // promises to fire this callback at most once per session; recovery
    // is the caller's responsibility (App-level supervisor will stop and
    // recreate the pipeline). The sink may be empty.
    using ErrorSink = std::function<void(CaptureError)>;

    virtual ~ICaptureSource() = default;

    virtual Result<void, CaptureError> start(const CaptureConfig& cfg, FrameSink sink) = 0;
    virtual void                       stop() noexcept = 0;

    // Pause keeps the source initialized but drops incoming frames without
    // notifying the sink — cheaper than stop/start when the user toggles.
    virtual void pause()  noexcept = 0;
    virtual void resume() noexcept = 0;

    [[nodiscard]] virtual bool isRunning() const noexcept = 0;

    // Default-empty error sink registration. Override in concrete sources
    // that detect device loss. Default implementation is a no-op so
    // existing tests / fakes don't have to implement it.
    virtual void setErrorSink(ErrorSink) noexcept {}
};

} // namespace steiger
