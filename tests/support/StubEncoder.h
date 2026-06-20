// ---------------------------------------------------------------------------
// StubEncoder — non-GPU IEncoder for tests.
//
// Synthesizes "packets" by acquiring a PacketPool slot and filling it with a
// few deterministic bytes. Drives PTS monotonically from the input frame's
// timestamp. IDR cadence is configurable; forceKeyframe() honoured the
// usual way.
//
// What the stub is good for:
//   * Exercising the buffer's push / snapshot under realistic packet rates
//     without needing NVENC.
//   * Verifying the encoder→buffer sink contract.
//
// What it isn't:
//   * A bitstream a muxer can write. The bytes aren't valid H.264.
// ---------------------------------------------------------------------------

#pragma once

#include "../../src/capture/CaptureFrame.h"
#include "../../src/encode/EncodedPacket.h"
#include "../../src/encode/IEncoder.h"
#include "../../src/encode/PacketPool.h"

#include <atomic>
#include <cstring>

namespace steiger::testing
{

class StubEncoder final : public IEncoder
{
public:
    struct StubConfig
    {
        std::uint32_t gopFrames   = 60;
        std::uint32_t packetBytes = 8 * 1024; // 8 KB synthesized payload
        std::uint32_t fps         = 60;
    };

    explicit StubEncoder(PacketPool& pool, StubConfig sc = {}) noexcept
        : pool_(pool), cfg_(sc) {}

    // IEncoder ----------------------------------------------------------------
    Result<void, EncoderError> initialize(ID3D11Device*, const EncoderConfig&,
                                           std::uint32_t, std::uint32_t,
                                           std::uint32_t fps,
                                           PacketSink sink) override
    {
        if (fps) cfg_.fps = fps;
        sink_ = std::move(sink);
        running_.store(true);
        frameIndex_.store(0);
        return Result<void, EncoderError>::ok();
    }

    Result<void, EncoderError> submitFrame(CaptureFrame frame) override
    {
        if (!running_.load()) return Result<void, EncoderError>::err(EncoderError::InternalFailure);

        auto pkt = pool_.acquire();
        if (!pkt) return Result<void, EncoderError>::err(EncoderError::OutOfResources);

        const std::uint32_t bytes = std::min(cfg_.packetBytes, pkt->capacity);
        // Deterministic payload — first 8 bytes carry the frame index so tests
        // can verify order without needing a real bitstream.
        std::memset(pkt->data, 0xAA, bytes);
        const auto idx = frameIndex_.fetch_add(1);
        std::memcpy(pkt->data, &idx, sizeof(idx));
        pkt->size = bytes;

        const std::uint64_t usecPerFrame = 1'000'000ull / (cfg_.fps ? cfg_.fps : 60u);
        pkt->ptsUsec      = static_cast<std::int64_t>(idx * usecPerFrame);
        pkt->dtsUsec      = pkt->ptsUsec;
        pkt->durationUsec = static_cast<std::uint32_t>(usecPerFrame);

        const bool forceIdr = forceIdr_.exchange(false);
        pkt->isKeyframe = forceIdr || (idx % cfg_.gopFrames == 0);

        if (sink_) sink_(std::move(*pkt));
        return Result<void, EncoderError>::ok();
    }

    void forceKeyframe() noexcept override { forceIdr_.store(true); }

    void shutdown() noexcept override
    {
        running_.store(false);
        sink_ = {};
    }

    [[nodiscard]] bool isRunning() const noexcept override
    {
        return running_.load();
    }

    // Test introspection
    [[nodiscard]] std::uint64_t framesSubmitted() const noexcept
    {
        return frameIndex_.load();
    }

private:
    PacketPool&                pool_;
    StubConfig                 cfg_;
    PacketSink                 sink_;
    std::atomic<bool>          running_{false};
    std::atomic<bool>          forceIdr_{false};
    std::atomic<std::uint64_t> frameIndex_{0};
};

} // namespace steiger::testing
