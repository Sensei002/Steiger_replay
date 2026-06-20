// ---------------------------------------------------------------------------
// IReplayBuffer — circular store of encoded packets.
//
// The buffer is the heart of an instant-replay app: it holds the last N
// seconds of *compressed* video so that the user's save hotkey is O(memcpy
// to disk) rather than re-encoding anything.
//
// Memory budget:
//   target span        = 120 seconds (max user-selectable)
//   target avg bitrate = 12 Mbps
//   -> ~180 MB at peak — fits the < 300 MB RAM target with room for
//      everything else.
//
// The implementation (Phase 3) uses:
//   * a fixed-capacity ring of EncodedPacket slots,
//   * a single packet-data slab allocator (no per-frame malloc),
//   * a single mutex held only long enough to push/pop indices.
//
// We do NOT use a lock-free MPMC queue: the buffer has exactly one writer
// (encoder thread) and one reader (the save operation), and a tiny critical
// section is simpler and easier to reason about under low-memory pressure.
// ---------------------------------------------------------------------------

#pragma once

#include "../encode/EncodedPacket.h"
#include "../core/Result.h"

#include <chrono>
#include <cstdint>
#include <functional>

namespace steiger
{

enum class BufferError : std::uint8_t
{
    None,
    NotInitialized,
    InsufficientHistory,   // user asked for 60s, we only have 10s
    OutOfMemory,
};

struct BufferStats
{
    std::uint32_t storedPackets   = 0;
    std::uint64_t storedBytes     = 0;
    std::int64_t  spanUsec        = 0;  // wall-clock span from oldest to newest packet
    std::uint32_t keyframesStored = 0;
};

class IReplayBuffer
{
public:
    virtual ~IReplayBuffer() = default;

    // span is the maximum amount of *time* the buffer retains. The slab
    // capacity is sized as span * peakBitrateKbps.
    virtual Result<void, BufferError> initialize(std::chrono::seconds span,
                                                  std::uint32_t peakBitrateKbps) = 0;

    // Encoder calls this. Buffer takes ownership of the packet and releases
    // it back to the pool when it ages out.
    virtual void push(EncodedPacket&& pkt) noexcept = 0;

    // Visits packets covering the last `span` seconds in chronological order,
    // starting from the nearest IDR at or before (now - span). The visitor
    // returns false to stop early. Read-only — packets stay in the buffer.
    using PacketVisitor = std::function<bool(const EncodedPacket&)>;
    virtual Result<void, BufferError> snapshotLast(std::chrono::seconds span,
                                                   PacketVisitor visit) = 0;

    // Drops everything; pool memory is retained.
    virtual void clear() noexcept = 0;

    [[nodiscard]] virtual BufferStats stats() const noexcept = 0;
};

} // namespace steiger
