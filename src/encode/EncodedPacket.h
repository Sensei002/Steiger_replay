// ---------------------------------------------------------------------------
// EncodedPacket — one NVENC output bitstream chunk (one frame, typically).
//
// Two ownership modes:
//
//   (a) Pooled — `pool` is non-null. The bytes live in a PacketPool slot.
//       Destruction returns the slot. Used by the encoder for scratch
//       NVENC output before the bytes are copied into the ReplayBuffer.
//
//   (b) Non-owning view — `pool` is null. The bytes belong to someone else
//       (typically the ReplayBuffer's slab). Destruction does nothing.
//       Used by the buffer's snapshot visitor and by the clip writer.
//
// Move-only. Copying would either double-release a pool slot or alias a
// non-owning view past its source's lifetime.
//
// `isKeyframe` is mandatory — the replay buffer needs it to find a valid
// IDR before saving a clip.
// ---------------------------------------------------------------------------

#pragma once

#include <cstdint>
#include <utility>

namespace steiger
{

class PacketPool;

struct EncodedPacket
{
    std::uint8_t* data         = nullptr;
    std::uint32_t size         = 0;   // valid bytes in `data`
    std::uint32_t capacity     = 0;   // pool slot capacity (>= size); 0 for views

    std::int64_t  ptsUsec      = 0;   // presentation timestamp, microseconds
    std::int64_t  dtsUsec      = 0;
    std::uint32_t durationUsec = 0;

    bool          isKeyframe   = false;

    PacketPool*   pool         = nullptr;
    std::uint32_t poolSlot     = 0;

    EncodedPacket() noexcept = default;

    EncodedPacket(EncodedPacket&& other) noexcept
        : data(other.data)
        , size(other.size)
        , capacity(other.capacity)
        , ptsUsec(other.ptsUsec)
        , dtsUsec(other.dtsUsec)
        , durationUsec(other.durationUsec)
        , isKeyframe(other.isKeyframe)
        , pool(other.pool)
        , poolSlot(other.poolSlot)
    {
        other.data = nullptr;
        other.pool = nullptr;
    }

    EncodedPacket& operator=(EncodedPacket&& other) noexcept
    {
        if (this != &other)
        {
            release();
            data         = other.data;
            size         = other.size;
            capacity     = other.capacity;
            ptsUsec      = other.ptsUsec;
            dtsUsec      = other.dtsUsec;
            durationUsec = other.durationUsec;
            isKeyframe   = other.isKeyframe;
            pool         = other.pool;
            poolSlot     = other.poolSlot;
            other.data   = nullptr;
            other.pool   = nullptr;
        }
        return *this;
    }

    EncodedPacket(const EncodedPacket&)            = delete;
    EncodedPacket& operator=(const EncodedPacket&) = delete;

    ~EncodedPacket() { release(); }

    // Idempotent. Returns the pool slot (if any) and zeroes the data pointer.
    void release() noexcept;
};

} // namespace steiger
