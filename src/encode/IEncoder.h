// ---------------------------------------------------------------------------
// IEncoder — abstract hardware encoder.
//
// Phase 4 implementation: NvencEncoder.
//
// Design notes:
//   * submitFrame() takes a CaptureFrame by value because we hand the
//     ID3D11Texture2D off to NVENC as a registered resource — there is no
//     CPU-side copy.
//   * Output packets are delivered via the sink callback so the encoder can
//     pace itself; callers never poll.
//   * forceKeyframe() is used by the buffer to insert an IDR before saving a
//     clip when no recent IDR is in range.
// ---------------------------------------------------------------------------

#pragma once

#include "EncoderConfig.h"
#include "EncodedPacket.h"
#include "../capture/CaptureFrame.h"
#include "../core/Result.h"

#include <cstdint>
#include <functional>

struct ID3D11Device;

namespace steiger
{

enum class EncoderError : std::uint8_t
{
    None,
    NvencUnavailable,        // driver too old / non-NVIDIA GPU
    UnsupportedCodec,
    UnsupportedResolution,
    DeviceLost,
    OutOfResources,
    InternalFailure,
};

class IEncoder
{
public:
    // Sink runs on the NVENC output thread. Implementations transfer
    // ownership of the packet to the sink; the sink is responsible for
    // releasing it (typically by handing it to the replay buffer which
    // releases on eviction).
    using PacketSink = std::function<void(EncodedPacket&&)>;

    virtual ~IEncoder() = default;

    // Initializes NVENC against the same D3D11 device the capture source
    // uses. Shared-device interop is what eliminates the GPU->GPU copy.
    virtual Result<void, EncoderError> initialize(ID3D11Device* device,
                                                  const EncoderConfig& cfg,
                                                  std::uint32_t width,
                                                  std::uint32_t height,
                                                  std::uint32_t fps,
                                                  PacketSink sink) = 0;

    virtual Result<void, EncoderError> submitFrame(CaptureFrame frame) = 0;

    // Forces an IDR on the next submitted frame.
    virtual void forceKeyframe() noexcept = 0;

    // Drains pending packets and tears down the session.
    virtual void shutdown() noexcept = 0;

    [[nodiscard]] virtual bool isRunning() const noexcept = 0;
};

} // namespace steiger
