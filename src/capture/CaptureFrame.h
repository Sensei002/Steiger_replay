// ---------------------------------------------------------------------------
// CaptureFrame — a GPU-resident frame produced by a capture source.
//
// Capture frames are never copied to system memory. Both WGC and DXGI Desktop
// Duplication hand us an ID3D11Texture2D that lives on the GPU; we forward
// that handle straight to NVENC via the registered-resource path. This keeps
// the CPU out of the critical loop.
//
// The frame owns a pool slot via RAII: when the CaptureFrame goes out of
// scope (after the encoder is done) the slot returns to the TexturePool and
// becomes available for the next capture. This mirrors EncodedPacket's
// ownership model.
//
// Move-only. Never copy a CaptureFrame — that would double-release the slot.
// ---------------------------------------------------------------------------

#pragma once

#include <cstdint>
#include <utility>
#include <wrl/client.h>

struct ID3D11Texture2D;

namespace steiger
{

class TexturePool; // forward — defined in TexturePool.h

struct CaptureFrame
{
    // GPU texture (BGRA8). The capture source documents its format; the
    // encoder advertises which it accepts. The pipeline is BGRA8 end-to-end
    // and NVENC performs CSC internally — measured negligible on Maxwell+.
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;

    // QPC-derived presentation time, 100-ns units. Used by the buffer (to
    // age frames out) and the muxer (to write PTS).
    std::int64_t  timestamp100ns = 0;

    std::uint32_t width   = 0;
    std::uint32_t height  = 0;

    // Monotonically increasing index from the capture source. Useful for
    // detecting dropped frames in the encoder.
    std::uint64_t sequence = 0;

    // Pool back-pointer for reclamation. Null for frames that weren't pooled
    // (e.g. test fixtures); in that case release() is a no-op.
    TexturePool*  pool     = nullptr;
    std::uint32_t poolSlot = 0;

    CaptureFrame() noexcept = default;

    CaptureFrame(CaptureFrame&& other) noexcept
        : texture(std::move(other.texture))
        , timestamp100ns(other.timestamp100ns)
        , width(other.width)
        , height(other.height)
        , sequence(other.sequence)
        , pool(other.pool)
        , poolSlot(other.poolSlot)
    {
        other.pool = nullptr;        // disarm the moved-from RAII
    }

    CaptureFrame& operator=(CaptureFrame&& other) noexcept
    {
        if (this != &other)
        {
            release();
            texture        = std::move(other.texture);
            timestamp100ns = other.timestamp100ns;
            width          = other.width;
            height         = other.height;
            sequence       = other.sequence;
            pool           = other.pool;
            poolSlot       = other.poolSlot;
            other.pool     = nullptr;
        }
        return *this;
    }

    CaptureFrame(const CaptureFrame&)            = delete;
    CaptureFrame& operator=(const CaptureFrame&) = delete;

    ~CaptureFrame() { release(); }

    // Idempotent. Returns the texture slot to its pool (if any) and drops
    // the ComPtr. Safe to call manually before destruction.
    void release() noexcept;
};

} // namespace steiger
