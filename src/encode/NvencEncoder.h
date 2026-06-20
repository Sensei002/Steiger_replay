// ---------------------------------------------------------------------------
// NvencEncoder — concrete IEncoder backed by NVIDIA NVENC.
//
// Implementation notes (full detail in NvencEncoder.cpp):
//
//   * nvEncodeAPI64.dll is loaded at runtime via LoadLibrary. The DLL ships
//     with the NVIDIA driver — no link-time dependency on the SDK.
//
//   * The encoder shares the D3D11 device with the capture source. Each
//     incoming CaptureFrame's ID3D11Texture2D is registered with NVENC
//     once (cached by raw pointer) and mapped per-submit. Zero CPU copies.
//
//   * Async mode is used on Windows: each output bitstream buffer is paired
//     with a CreateEvent handle. A dedicated output thread waits on the
//     events, locks the bitstream, copies into a PacketPool slot, and
//     delivers the EncodedPacket to the PacketSink (which the ReplayBuffer
//     immediately copies into its slab).
//
//   * forceKeyframe() sets an atomic that the next submitFrame consumes;
//     the buffer uses this when no IDR exists within the user's snapshot
//     window.
//
//   * Heavy headers (nvEncodeAPI.h, d3d11.h) are quarantined inside the
//     PImpl — this header stays cheap to include.
// ---------------------------------------------------------------------------

#pragma once

#include "IEncoder.h"

#include <memory>

namespace steiger
{

class PacketPool;

class NvencEncoder final : public IEncoder
{
public:
    // packetPool supplies storage for output bitstreams handed to the sink.
    // Caller owns the pool and must outlive the encoder.
    explicit NvencEncoder(PacketPool& packetPool) noexcept;
    ~NvencEncoder() override;

    NvencEncoder(const NvencEncoder&)            = delete;
    NvencEncoder& operator=(const NvencEncoder&) = delete;

    Result<void, EncoderError> initialize(ID3D11Device* device,
                                          const EncoderConfig& cfg,
                                          std::uint32_t width,
                                          std::uint32_t height,
                                          std::uint32_t fps,
                                          PacketSink sink) override;

    Result<void, EncoderError> submitFrame(CaptureFrame frame) override;

    void forceKeyframe() noexcept override;

    void shutdown() noexcept override;

    [[nodiscard]] bool isRunning() const noexcept override;

    // Quick capability probe — loads the DLL, asks for the function list,
    // and unloads. Used at startup so the UI can show a clean error before
    // the user picks any settings.
    [[nodiscard]] static bool isAvailableOnThisSystem() noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace steiger
