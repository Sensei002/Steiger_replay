// ---------------------------------------------------------------------------
// EncoderConfig — user-facing encoder settings.
//
// Tunes NVENC. The three presets shown in the UI map to fixed combinations
// of these knobs so users don't see a wall of advanced options.
//
//   Performance — P1 preset, ultra-low-latency tuning, CBR-LL, low look-ahead.
//                 Lowest GPU draw on a GTX 950; default.
//   Balanced    — P4 preset, low-latency tuning, CBR-LL, 4 b-frames.
//   Quality     — P7 preset, low-latency tuning, VBR_HQ, 4 b-frames + AQ.
// ---------------------------------------------------------------------------

#pragma once

#include <cstdint>

namespace steiger
{

enum class EncoderCodec : std::uint8_t
{
    H264,   // baseline NVENC; works on every supported GPU back to Kepler
    HEVC,   // Maxwell 2nd-gen+ (GTX 950 supports HEVC encode)
};

enum class EncoderPreset : std::uint8_t
{
    Performance,
    Balanced,
    Quality,
};

enum class RateControl : std::uint8_t
{
    ConstantBitrate,
    VariableBitrate,
    Constqp,        // for clip-quality testing only
};

struct EncoderConfig
{
    EncoderCodec  codec       = EncoderCodec::H264;
    EncoderPreset preset      = EncoderPreset::Performance;
    RateControl   rateControl = RateControl::ConstantBitrate;

    // Kbps. UI clamps to 4000–60000 depending on resolution/preset.
    std::uint32_t bitrateKbps = 12000;

    // GOP length in frames. 0 = use codec default (typically framerate * 2).
    std::uint32_t gopLengthFrames = 60;

    // 0 disables B-frames entirely; required for the lowest latency preset.
    std::uint8_t  bFrames = 0;

    // Async depth — NVENC pipelining. 1 is lowest latency; 2 gives a small
    // throughput win on the i5-4460 without measurable replay-save delay.
    std::uint8_t  asyncDepth = 1;

    // ---------------------------------------------------------------------
    // Presets
    // ---------------------------------------------------------------------
    [[nodiscard]] static constexpr EncoderConfig performanceDefault() noexcept
    {
        return { EncoderCodec::H264, EncoderPreset::Performance,
                 RateControl::ConstantBitrate,
                 /*kbps=*/  10000,
                 /*gop=*/   60,
                 /*bframes=*/0,
                 /*async=*/  1 };
    }

    [[nodiscard]] static constexpr EncoderConfig balancedDefault() noexcept
    {
        return { EncoderCodec::H264, EncoderPreset::Balanced,
                 RateControl::ConstantBitrate, 16000, 60, 2, 2 };
    }

    [[nodiscard]] static constexpr EncoderConfig qualityDefault() noexcept
    {
        return { EncoderCodec::HEVC, EncoderPreset::Quality,
                 RateControl::VariableBitrate, 25000, 120, 3, 2 };
    }
};

} // namespace steiger
