// ---------------------------------------------------------------------------
// IFrameConverter — optional GPU-side colour-space step between capture and
// NVENC.
//
// On modern drivers NVENC accepts BGRA8 directly (NV_ENC_BUFFER_FORMAT_ARGB)
// and converts to NV12 internally. On older NVIDIA stacks (the GTX 950
// target class is a borderline case) the internal converter can become a
// measurable hot path during scene-change spikes. Surfacing the step as an
// interface lets us swap a hand-written compute shader in without touching
// the encoder.
//
// The default `PassthroughConverter` returns the input texture unchanged —
// NVENC keeps its internal conversion. The encoder calls `convert()`
// once per submitted frame; conversion must be in-place or produce a
// texture in a converter-owned pool. Either way the returned reference is
// only valid until the next `convert()` call on the same converter.
//
// SOLID-ish notes:
//   * The encoder depends on this abstraction, not on a concrete D3D shader.
//   * Adding a converter requires zero changes in capture / buffer / muxer.
//   * Default impl preserves current behaviour (no behavioural change in
//     Phase 7 — only the seam is added).
// ---------------------------------------------------------------------------

#pragma once

#include "../capture/CaptureFrame.h"
#include "../core/Result.h"

#include <cstdint>

struct ID3D11Device;

namespace steiger
{

enum class ConverterError : std::uint8_t
{
    None,
    NotInitialized,
    ShaderCompileFailed,
    InternalFailure,
};

enum class ConverterFormat : std::uint8_t
{
    PassthroughBGRA,   // NVENC handles BGRA→NV12 itself
    NV12,              // pre-converted; encoder must submit as NV12
};

class IFrameConverter
{
public:
    virtual ~IFrameConverter() = default;

    virtual Result<void, ConverterError> initialize(ID3D11Device* device,
                                                     std::uint32_t width,
                                                     std::uint32_t height) = 0;

    // Returns a CaptureFrame whose texture is the converter's output.
    // The default passthrough simply forwards `in` unchanged.
    virtual CaptureFrame convert(CaptureFrame&& in) = 0;

    [[nodiscard]] virtual ConverterFormat outputFormat() const noexcept = 0;
    virtual void shutdown() noexcept = 0;
};

// Default no-op converter. Lives in the header — it has no state and lets
// callers skip the std::unique_ptr<IFrameConverter> indirection entirely.
class PassthroughConverter final : public IFrameConverter
{
public:
    Result<void, ConverterError>
    initialize(ID3D11Device*, std::uint32_t, std::uint32_t) override
    {
        return Result<void, ConverterError>::ok();
    }

    CaptureFrame convert(CaptureFrame&& in) override { return std::move(in); }

    [[nodiscard]] ConverterFormat outputFormat() const noexcept override
    {
        return ConverterFormat::PassthroughBGRA;
    }

    void shutdown() noexcept override {}
};

} // namespace steiger
