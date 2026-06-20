// ---------------------------------------------------------------------------
// App.cpp — composition root.
//
// Bootstrap order (each step depends on the ones before it):
//
//   1. FileLogger          — diagnostics for everything below
//   2. Config              — user-tunable knobs
//   3. D3D11Context        — shared device + DXGI adapter
//   4. PacketPool          — encoder bitstream scratch
//   5. ReplayBuffer        — sized for bufferSpan × peak bitrate
//   6. NvencEncoder        — submits → buffer
//   7. CaptureSource       — produces → encoder
//   8. Mp4Muxer            — reads ← buffer on hotkey
//   9. Win32HotkeyManager  — F8 / F9 / F10
//  10. MainWindow          — UI + tray + view-model push
//  11. Stats poller        — 4 Hz tick, pushes ViewModel to MainWindow
//
// Teardown reverses the order (hotkeys → window → capture → encoder → buffer
// → pools → context → config → logger).
// ---------------------------------------------------------------------------

#include "App.h"

#include "core/Config.h"
#include "core/FileLogger.h"
#include "core/Logger.h"
#include "core/ThreadName.h"

#include "platform/D3D11Context.h"
#include "platform/WindowsUtils.h"

#include "capture/CaptureSourceFactory.h"
#include "capture/ICaptureSource.h"

#include "encode/EncodedPacket.h"
#include "encode/IEncoder.h"
#include "encode/NvencEncoder.h"
#include "encode/PacketPool.h"

#include "buffer/IReplayBuffer.h"
#include "buffer/ReplayBuffer.h"

#include "clip/Mp4Muxer.h"
#include "clip/RetentionPruner.h"

#include "hotkey/IHotkeyManager.h"
#include "hotkey/Win32HotkeyManager.h"

#include "ui/ClipBrowser.h"
#include "ui/MainWindow.h"
#include "ui/Views.h"

#include <Windows.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <thread>

namespace steiger
{

namespace
{

// ---- resolution → (w, h, fps) -------------------------------------------
struct Geometry { std::uint32_t w, h, fps; };

[[nodiscard]] Geometry resolveGeometry(Resolution r) noexcept
{
    switch (r)
    {
    case Resolution::P1080_60: return { 1920, 1080, 60 };
    case Resolution::P1080_30: return { 1920, 1080, 30 };
    case Resolution::P720_60:  return { 1280,  720, 60 };
    case Resolution::P720_30:  return { 1280,  720, 30 };
    }
    return { 1920, 1080, 60 };
}

void logf(ILogger* lg, LogLevel lv, const char* fmt, ...) noexcept
{
    if (!lg) return;
    char buf[512];
    va_list a; va_start(a, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, a);
    va_end(a);
    lg->log(lv, buf);
}

} // namespace

// ===========================================================================
// PImpl — owns every subsystem
// ===========================================================================
struct App::Impl
{
    Config                              cfg;

    std::unique_ptr<FileLogger>         logger;
    std::unique_ptr<D3D11Context>       d3d;
    std::unique_ptr<PacketPool>         packetPool;
    std::unique_ptr<ReplayBuffer>       buffer;
    std::unique_ptr<NvencEncoder>       encoder;
    std::unique_ptr<ICaptureSource>     capture;
    std::unique_ptr<Mp4Muxer>           muxer;
    std::unique_ptr<Win32HotkeyManager> hotkeys;
    std::unique_ptr<MainWindow>         window;
    std::unique_ptr<ClipBrowser>        browser;

    // Live counters
    std::atomic<bool>                   recording{true};
    std::atomic<std::uint32_t>          observedFps{0};
    std::atomic<std::uint64_t>          framesThisSecond{0};
    std::atomic<std::uint64_t>          savedClips{0};

    std::atomic<bool>                   statsRunning{false};
    std::thread                         statsThread;

    // Device-lost recovery state. Capture/encoder error sinks set
    // `deviceLostPending` from any thread; the stats poller observes the
    // flag on its 4 Hz tick and runs `recreatePipeline()` on the UI side.
    std::atomic<bool>                   deviceLostPending{false};
    std::atomic<std::uint32_t>          deviceLostRecoveries{0};

    // Throttle for "buffer near capacity" log entries (every 30 s).
    std::chrono::steady_clock::time_point lastPressureLog{};

    Geometry                            geom{1920, 1080, 60};

    // Capture config persisted from initial start, so the supervisor can
    // restart capture with identical settings after a device-loss event.
    CaptureConfig                       captureCfg{};

    // Build (or rebuild) the capture source for the current config and
    // wire its frame + error sinks. Used during bootstrap and on recovery.
    Result<void, CaptureError> startCapture(ILogger* log) noexcept;

    // Tears down GPU subsystems (capture, encoder, d3d) and rebuilds them.
    // The replay buffer, muxer, hotkeys, window and config are preserved —
    // saved clips remain valid; in-flight encoder packets are dropped.
    bool recreateGpu(ILogger* log) noexcept;
};

// ---------------------------------------------------------------------------
// Impl::startCapture — build CaptureSource and wire sinks
// ---------------------------------------------------------------------------
Result<void, CaptureError> App::Impl::startCapture(ILogger* log) noexcept
{
    capture = createCaptureSource(*d3d);
    if (!capture)
        return Result<void, CaptureError>::err(CaptureError::NotSupportedOnThisSystem);

    Impl* self = this;
    auto frameSink = [self](CaptureFrame&& f) noexcept {
        if (!self->recording.load(std::memory_order_relaxed)) return;
        self->framesThisSecond.fetch_add(1, std::memory_order_relaxed);
        (void)self->encoder->submitFrame(std::move(f));
    };

    auto errorSink = [self, log](CaptureError e) noexcept {
        if (log)
        {
            logf(log, LogLevel::Warn,
                 "Capture error sink: %u — flagging device-lost",
                 static_cast<unsigned>(e));
        }
        self->deviceLostPending.store(true, std::memory_order_release);
    };
    capture->setErrorSink(std::move(errorSink));

    return capture->start(captureCfg, std::move(frameSink));
}

// ---------------------------------------------------------------------------
// Impl::recreateGpu — supervisor recovery cycle
// ---------------------------------------------------------------------------
bool App::Impl::recreateGpu(ILogger* log) noexcept
{
    if (log) log->log(LogLevel::Warn, "Device-lost recovery: rebuilding GPU pipeline");

    // Tear down GPU subsystems in reverse construction order. We deliberately
    // hold onto the buffer + muxer + window so saved clips and UI state survive.
    if (capture) capture->stop();
    capture.reset();
    if (encoder) encoder->shutdown();
    encoder.reset();
    d3d.reset();

    // Brief back-off — driver TDR takes ~2s to settle on most NVIDIA setups.
    ::Sleep(500);

    d3d = std::make_unique<D3D11Context>();
    if (!d3d->create())
    {
        if (log) log->log(LogLevel::Fatal, "Device-lost recovery: D3D11 recreate failed");
        return false;
    }

    encoder = std::make_unique<NvencEncoder>(*packetPool);
    {
        auto sink = [buf = buffer.get()](EncodedPacket&& p) noexcept {
            buf->push(std::move(p));
        };
        auto r = encoder->initialize(d3d->device(), cfg.encoder,
                                     geom.w, geom.h, geom.fps, std::move(sink));
        if (r.isErr())
        {
            if (log) log->log(LogLevel::Fatal, "Device-lost recovery: NVENC reinit failed");
            return false;
        }
    }

    if (startCapture(log).isErr())
    {
        if (log) log->log(LogLevel::Fatal, "Device-lost recovery: capture restart failed");
        return false;
    }

    // Force an IDR so the buffer's next clip span is decodable end-to-end.
    encoder->forceKeyframe();

    const auto recoveries = deviceLostRecoveries.fetch_add(1) + 1;
    if (log) logf(log, LogLevel::Info,
                  "Device-lost recovery: pipeline restored (recovery #%u)",
                  static_cast<unsigned>(recoveries));
    return true;
}

// ===========================================================================
// App
// ===========================================================================
App::App(HINSTANCE instance, int showCmd) noexcept
    : instance_{instance}
    , showCmd_{showCmd}
    , impl_{std::make_unique<Impl>()}
{}

App::~App()
{
    if (!impl_) return;

    // Stop the world in reverse construction order. Each step is idempotent
    // — if a subsystem failed to start during bootstrap, its destructor is
    // still safe to call.
    impl_->statsRunning.store(false);
    if (impl_->statsThread.joinable()) impl_->statsThread.join();

    if (impl_->hotkeys) impl_->hotkeys->stop();
    if (impl_->capture) impl_->capture->stop();
    if (impl_->encoder) impl_->encoder->shutdown();

    impl_->window.reset();
    impl_->muxer.reset();
    impl_->capture.reset();
    impl_->encoder.reset();
    impl_->buffer.reset();
    impl_->packetPool.reset();
    impl_->d3d.reset();
    impl_->hotkeys.reset();
    impl_->browser.reset();
    impl_->logger.reset();
}

// ---------------------------------------------------------------------------
int App::run()
{
    // ----- 1. Logger ---------------------------------------------------
    impl_->logger = std::make_unique<FileLogger>();
    impl_->logger->start();
    impl_->logger->setLevel(LogLevel::Info);
    auto* log = impl_->logger.get();
    log->log(LogLevel::Info, "STEiGER Replay starting");

    // ----- 2. Config ---------------------------------------------------
    impl_->cfg  = Config::loadOrDefault();
    impl_->geom = resolveGeometry(impl_->cfg.resolution);
    logf(log, LogLevel::Info,
         "Config: %ux%u @ %u, preset=%u codec=%u bitrate=%u kbps",
         impl_->geom.w, impl_->geom.h, impl_->geom.fps,
         static_cast<unsigned>(impl_->cfg.encoder.preset),
         static_cast<unsigned>(impl_->cfg.encoder.codec),
         impl_->cfg.encoder.bitrateKbps);

    // ----- 3. D3D11 ----------------------------------------------------
    impl_->d3d = std::make_unique<D3D11Context>();
    if (!impl_->d3d->create())
    {
        log->log(LogLevel::Fatal, "Failed to create D3D11 device");
        ::MessageBoxW(nullptr,
            L"Failed to initialize Direct3D 11. Update your GPU drivers and try again.",
            L"STEiGER Replay", MB_OK | MB_ICONERROR);
        return 1;
    }
    if (!impl_->d3d->isNvidiaGpu())
    {
        log->log(LogLevel::Warn, "No NVIDIA GPU detected — NVENC will be unavailable");
    }

    if (!NvencEncoder::isAvailableOnThisSystem())
    {
        log->log(LogLevel::Fatal, "NVENC not available on this system");
        ::MessageBoxW(nullptr,
            L"NVIDIA NVENC was not detected.\n\n"
            L"STEiGER Replay needs an NVIDIA GPU (Maxwell or newer) with a current driver.",
            L"STEiGER Replay", MB_OK | MB_ICONERROR);
        return 2;
    }

    // ----- 4. Pools, buffer ------------------------------------------
    // Slot size: 256 KB covers 1080p60 H.264 packets at 20 Mbps with margin.
    // For 720p/HEVC the headroom is even larger.
    impl_->packetPool = std::make_unique<PacketPool>();
    if (!impl_->packetPool->initialize(/*slotBytes=*/256u * 1024u, /*slotCount=*/16u))
    {
        log->log(LogLevel::Fatal, "PacketPool init failed");
        return 3;
    }

    impl_->buffer = std::make_unique<ReplayBuffer>();
    {
        auto r = impl_->buffer->initialize(
            std::chrono::seconds(static_cast<int>(impl_->cfg.bufferSpan)),
            impl_->cfg.encoder.bitrateKbps);
        if (!r.isOk())
        {
            log->log(LogLevel::Fatal, "ReplayBuffer init failed");
            return 4;
        }
    }
    logf(log, LogLevel::Info, "ReplayBuffer capacity = %llu bytes",
         static_cast<unsigned long long>(impl_->buffer->slabCapacity()));

    // ----- 5. Encoder ------------------------------------------------
    impl_->encoder = std::make_unique<NvencEncoder>(*impl_->packetPool);
    {
        auto sink = [buf = impl_->buffer.get()](EncodedPacket&& p) noexcept {
            buf->push(std::move(p));
        };
        auto r = impl_->encoder->initialize(
            impl_->d3d->device(),
            impl_->cfg.encoder,
            impl_->geom.w, impl_->geom.h, impl_->geom.fps,
            std::move(sink));
        if (!r.isOk())
        {
            log->log(LogLevel::Fatal, "NvencEncoder init failed");
            return 5;
        }
    }

    // ----- 6. Capture ------------------------------------------------
    impl_->captureCfg = {};
    impl_->captureCfg.targetWidth     = impl_->geom.w;
    impl_->captureCfg.targetHeight    = impl_->geom.h;
    impl_->captureCfg.targetFrameRate = impl_->geom.fps;
    impl_->captureCfg.includeCursor   = true;
    impl_->captureCfg.targetIsWindow  = false;
    impl_->captureCfg.monitor.hmonitor = reinterpret_cast<std::uint64_t>(
        win::monitorForWindowOrPrimary(nullptr));

    if (impl_->startCapture(log).isErr())
    {
        log->log(LogLevel::Fatal, "Capture start failed");
        return 7;
    }

    // ----- 7. Muxer --------------------------------------------------
    impl_->muxer = std::make_unique<Mp4Muxer>(Mp4Muxer::StreamConfig{
        impl_->cfg.encoder.codec,
        impl_->geom.w, impl_->geom.h, impl_->geom.fps,
        impl_->cfg.encoder.bitrateKbps });

    // ----- 8. Clip browser + startup retention prune --------------
    impl_->browser = std::make_unique<ClipBrowser>();
    impl_->browser->setDirectory(impl_->cfg.clipDirectory);
    {
        RetentionPolicy rp{};
        rp.maxCount = impl_->cfg.maxClipsRetained;
        rp.maxBytes = static_cast<std::uint64_t>(impl_->cfg.maxClipDirMegabytes)
                       * 1024ull * 1024ull;
        const auto rep = RetentionPruner::prune(impl_->cfg.clipDirectory, rp, log);
        if (rep.filesDeleted > 0)
        {
            logf(log, LogLevel::Info,
                 "Startup retention prune: %u files removed, %llu MB reclaimed (%u scanned)",
                 rep.filesDeleted,
                 static_cast<unsigned long long>(rep.bytesReclaimed >> 20),
                 rep.scanned);
        }
    }

    // ----- 9. Hotkeys ------------------------------------------------
    impl_->hotkeys = std::make_unique<Win32HotkeyManager>();
    {
        Impl* self = impl_.get();
        auto handler = [self, log](HotkeyAction a) noexcept {
            switch (a)
            {
            case HotkeyAction::SaveReplay:
            {
                if (!self->buffer) return;
                const auto span = std::chrono::seconds(
                    static_cast<int>(self->cfg.defaultSaveSpan));
                self->muxer->saveLast(span, *self->buffer,
                                       self->cfg.clipDirectory,
                                       L"replay",
                                       [self, log](auto res) {
                    if (res.isOk())
                    {
                        self->savedClips.fetch_add(1);
                        log->log(LogLevel::Info, "Clip saved");
                        if (self->browser) self->browser->refresh();

                        // Trim the directory after every successful save —
                        // bounds disk use without a separate worker.
                        RetentionPolicy rp{};
                        rp.maxCount = self->cfg.maxClipsRetained;
                        rp.maxBytes = static_cast<std::uint64_t>(
                                            self->cfg.maxClipDirMegabytes)
                                      * 1024ull * 1024ull;
                        RetentionPruner::prune(self->cfg.clipDirectory, rp, log);
                    }
                    else
                    {
                        log->log(LogLevel::Warn, "Clip save failed");
                    }
                });
                self->encoder->forceKeyframe();
                break;
            }
            case HotkeyAction::PauseRecording:
                self->recording.store(false);
                if (self->capture) self->capture->pause();
                log->log(LogLevel::Info, "Recording paused");
                break;
            case HotkeyAction::ResumeRecording:
                self->recording.store(true);
                if (self->capture) self->capture->resume();
                log->log(LogLevel::Info, "Recording resumed");
                break;
            }
        };
        if (!impl_->hotkeys->start(std::move(handler)).isOk())
            log->log(LogLevel::Warn, "Hotkey thread failed to start");

        impl_->hotkeys->bind(HotkeyAction::SaveReplay,      impl_->cfg.saveReplay);
        impl_->hotkeys->bind(HotkeyAction::PauseRecording,  impl_->cfg.pauseRecord);
        impl_->hotkeys->bind(HotkeyAction::ResumeRecording, impl_->cfg.resumeRecord);
    }

    // ----- 10. Window ------------------------------------------------
    impl_->window = std::make_unique<MainWindow>();
    MainWindow::Callbacks wcb;
    {
        Impl* self = impl_.get();
        wcb.onRequestSave   = [self] {
            if (self->hotkeys) self->hotkeys->unbind(HotkeyAction::SaveReplay);
            // direct fire instead
            self->muxer->saveLast(
                std::chrono::seconds(static_cast<int>(self->cfg.defaultSaveSpan)),
                *self->buffer, self->cfg.clipDirectory, L"replay", {});
        };
        wcb.onTogglePause   = [self] {
            const bool wasRecording = self->recording.load();
            if (wasRecording) { self->capture->pause();  self->recording.store(false); }
            else              { self->capture->resume(); self->recording.store(true);  }
        };
        wcb.onQuitRequested = [self] {
            ::PostQuitMessage(0);
        };
        wcb.onRefreshClips  = [self] { if (self->browser) self->browser->refresh(); };
    }

    if (!impl_->window->create(instance_,
        impl_->cfg.startMinimized ? SW_HIDE : showCmd_, wcb))
    {
        log->log(LogLevel::Fatal, "MainWindow creation failed");
        return 8;
    }
    impl_->window->setClipBrowser(impl_->browser.get());

    // ----- 11. Stats poller ---------------------------------------
    impl_->statsRunning.store(true);
    impl_->statsThread = std::thread([this, log] {
        win::setCurrentThreadName(L"steiger.ui-poll");
        auto lastFpsTick = std::chrono::steady_clock::now();
        while (impl_->statsRunning.load())
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(250));

            // ---- device-lost recovery supervisor --------------------------
            if (impl_->deviceLostPending.exchange(false, std::memory_order_acq_rel))
            {
                const bool ok = impl_->recreateGpu(log);
                if (!ok)
                {
                    // Schedule another attempt one tick later; capture sink is
                    // gone so we can't lose more frames in the meantime.
                    impl_->deviceLostPending.store(true);
                    std::this_thread::sleep_for(std::chrono::milliseconds(750));
                }
            }

            const auto now = std::chrono::steady_clock::now();
            const auto since = std::chrono::duration_cast<std::chrono::milliseconds>(
                                   now - lastFpsTick).count();
            if (since >= 1000)
            {
                const auto frames = impl_->framesThisSecond.exchange(0);
                impl_->observedFps.store(static_cast<std::uint32_t>(
                    frames * 1000ull / since));
                lastFpsTick = now;
            }

            views::ViewModel vm;
            vm.recording           = impl_->recording.load();
            vm.nvencAvailable      = true;
            vm.captureRunning      = impl_->capture && impl_->capture->isRunning();
            vm.fps                 = impl_->observedFps.load();
            vm.bufferStats         = impl_->buffer ? impl_->buffer->stats() : BufferStats{};
            vm.bufferCapacityBytes = impl_->buffer ? impl_->buffer->slabCapacity() : 0;
            vm.droppedPackets      = impl_->buffer ? impl_->buffer->totalDropped() : 0;
            vm.savedClips          = impl_->savedClips.load();
            vm.config              = impl_->cfg;
            vm.deviceLost          = impl_->deviceLostPending.load();

            // ---- buffer pressure ----------------------------------------
            vm.bufferPressure = 0.0f;
            if (vm.bufferCapacityBytes > 0)
            {
                vm.bufferPressure = static_cast<float>(
                    static_cast<double>(vm.bufferStats.storedBytes)
                    / static_cast<double>(vm.bufferCapacityBytes));
                if (vm.bufferPressure > 1.0f) vm.bufferPressure = 1.0f;
            }
            const bool highPressure = vm.bufferPressure > 0.85f;
            if (highPressure)
            {
                const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
                    now - impl_->lastPressureLog).count();
                if (elapsed >= 30)
                {
                    logf(log, LogLevel::Warn,
                         "Replay buffer pressure high: %.0f%% of %llu MB",
                         vm.bufferPressure * 100.0f,
                         static_cast<unsigned long long>(vm.bufferCapacityBytes >> 20));
                    impl_->lastPressureLog = now;
                }
            }

            wchar_t status[200];
            if (vm.deviceLost)
            {
                ::swprintf_s(status, L"GPU device lost — recovering…");
            }
            else if (!vm.recording)
            {
                ::swprintf_s(status, L"Paused  ·  %llu clips saved this session",
                              static_cast<unsigned long long>(vm.savedClips));
            }
            else if (highPressure)
            {
                ::swprintf_s(status,
                    L"Recording  ·  %u fps  ·  buffer %.0f%% full — drops possible",
                    vm.fps, vm.bufferPressure * 100.0f);
            }
            else
            {
                ::swprintf_s(status,
                    L"Recording  ·  %u fps  ·  %u packets buffered  ·  %llu clips saved",
                    vm.fps, vm.bufferStats.storedPackets,
                    static_cast<unsigned long long>(vm.savedClips));
            }
            vm.statusLine = status;

            impl_->window->setViewModel(std::move(vm));
        }
    });

    // ----- Run -------------------------------------------------------
    log->log(LogLevel::Info, "Entering message loop");
    const int rc = impl_->window->runMessageLoop();
    log->log(LogLevel::Info, "Message loop exited");

    impl_->cfg.save(); // persist last-known config
    return rc;
}

} // namespace steiger
