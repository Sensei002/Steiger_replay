// ---------------------------------------------------------------------------
// ReplayBuffer — concrete circular store of encoded packets.
//
// Storage model:
//
//   * `slab_` is one contiguous std::vector<std::uint8_t> sized for the full
//     buffer span at peak bitrate. Packet payloads are copied into it on
//     push() and read back as views during snapshotLast(). One allocation
//     at startup; zero allocations afterward.
//
//   * `index_` is a std::deque of small fixed-size metadata records
//     describing each live packet (offset in slab, payload size, pts, dts,
//     duration, keyframe flag). Deque gives O(1) push_back / pop_front
//     with no reallocation churn as the ring drains.
//
// Lifecycle of a slab byte:
//   push  → bytes copied to slab[head_..head_+size); head_ advances.
//   age   → either time-based (older than spanLimit_) or size-based
//           (no room for the new packet) eviction pops the chronological
//           front of the deque and reclaims those bytes.
//   wrap  → when head_ + size > slab.size(), a "padding" index entry
//           covers [head_, slab.size()), head_ wraps to 0, and the new
//           packet writes from the start of the slab.
//
// Why pad-on-wrap (rather than splitting a packet across the slab end):
// snapshot/save needs to memcpy each packet to libavformat in one shot. A
// split payload would force every consumer to handle the wrap. Padding
// costs at most one packet's worth of slack — measured well under 0.1%.
//
// Threading:
//   * push()         — encoder thread
//   * snapshotLast() — clip-writer thread
//   * clear/stats    — any thread
// All four hold a single mutex. The snapshot visitor runs under the lock,
// briefly stalling the encoder (~tens of ms for a 60 s clip on SSD). This
// is acceptable for a hotkey-driven save and trivially simpler than the
// double-buffered or RCU alternatives.
// ---------------------------------------------------------------------------

#pragma once

#include "IReplayBuffer.h"

#include <chrono>
#include <cstdint>
#include <deque>
#include <mutex>
#include <vector>

namespace steiger
{

class ReplayBuffer final : public IReplayBuffer
{
public:
    ReplayBuffer() = default;
    ~ReplayBuffer() override;

    ReplayBuffer(const ReplayBuffer&)            = delete;
    ReplayBuffer& operator=(const ReplayBuffer&) = delete;

    Result<void, BufferError> initialize(std::chrono::seconds span,
                                          std::uint32_t peakBitrateKbps) override;

    void push(EncodedPacket&& pkt) noexcept override;

    Result<void, BufferError> snapshotLast(std::chrono::seconds span,
                                            PacketVisitor visit) override;

    void clear() noexcept override;

    [[nodiscard]] BufferStats stats() const noexcept override;

    // Diagnostics — useful in tests and the logger; not part of IReplayBuffer.
    [[nodiscard]] std::uint64_t totalDropped() const noexcept;
    [[nodiscard]] std::uint64_t slabCapacity() const noexcept;

private:
    struct IndexEntry
    {
        std::uint64_t offset;       // start in slab_
        std::uint32_t totalBytes;   // includes alignment / padding-block size
        std::uint32_t payloadBytes; // valid bytes; 0 for padding
        std::int64_t  ptsUsec;      // for padding, inherits previous packet pts
        std::int64_t  dtsUsec;
        std::uint32_t durationUsec;
        bool          isKeyframe;
        bool          isPadding;
    };

    void evictOldestLocked() noexcept;

    mutable std::mutex          mutex_;
    std::vector<std::uint8_t>   slab_;
    std::deque<IndexEntry>      index_;
    std::uint64_t               head_         = 0;
    std::uint64_t               usedBytes_    = 0;
    std::uint64_t               totalPushed_  = 0;
    std::uint64_t               totalDropped_ = 0;
    std::chrono::microseconds   spanLimit_{0};
};

} // namespace steiger
