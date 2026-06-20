// ---------------------------------------------------------------------------
// StubCaptureSource — non-GPU ICaptureSource for tests.
//
// Driven by an explicit `tick()` call rather than a background thread —
// keeps tests deterministic and side-steps the question of when the WGC
// worker has emitted a frame. Frames have no real texture (the ComPtr stays
// null) — the buffer + encoder paths under test never dereference it.
// ---------------------------------------------------------------------------

#pragma once

#include "../../src/capture/CaptureFrame.h"
#include "../../src/capture/ICaptureSource.h"

#include <atomic>
#include <chrono>

namespace steiger::testing
{

class StubCaptureSource final : public ICaptureSource
{
public:
    Result<void, CaptureError> start(const CaptureConfig& cfg, FrameSink sink) override
    {
        sink_  = std::move(sink);
        cfg_   = cfg;
        running_.store(true);
        sequence_ = 0;
        return Result<void, CaptureError>::ok();
    }

    void stop() noexcept override
    {
        running_.store(false);
        sink_ = {};
    }

    void pause()  noexcept override { paused_.store(true);  }
    void resume() noexcept override { paused_.store(false); }
    [[nodiscard]] bool isRunning() const noexcept override { return running_.load(); }

    void setErrorSink(ErrorSink s) noexcept override { errorSink_ = std::move(s); }

    // -------------------------------------------------------------------
    // Test API
    // -------------------------------------------------------------------

    // Synthesizes and delivers a single frame. Caller controls the
    // timestamp so that tests can drive any cadence.
    void tick(std::int64_t timestamp100ns) noexcept
    {
        if (!running_.load() || paused_.load()) return;
        CaptureFrame f{};
        f.timestamp100ns = timestamp100ns;
        f.width          = cfg_.targetWidth;
        f.height         = cfg_.targetHeight;
        f.sequence       = sequence_.fetch_add(1);
        if (sink_) sink_(std::move(f));
    }

    void simulateDeviceLost() noexcept
    {
        if (errorSink_) errorSink_(CaptureError::DeviceLost);
        running_.store(false);
    }

private:
    FrameSink                  sink_;
    ErrorSink                  errorSink_;
    CaptureConfig              cfg_{};
    std::atomic<bool>          running_{false};
    std::atomic<bool>          paused_{false};
    std::atomic<std::uint64_t> sequence_{0};
};

} // namespace steiger::testing
