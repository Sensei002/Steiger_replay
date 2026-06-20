// ---------------------------------------------------------------------------
// ReplayBuffer.cpp — see header for the data-structure rationale.
//
// Ring-buffer invariant (after every successful push):
//
//   The chronological order of entries in `index_` matches the ring order
//   of their slab offsets. Pop-front (evict-oldest) therefore frees the
//   bytes that the next push is logically about to overwrite.
//
//   Padding entries are inserted by the wrap path. They have isPadding=true
//   and totalBytes equal to the slack at the tail of the slab. They are
//   handled transparently by the snapshot walker.
// ---------------------------------------------------------------------------

#include "ReplayBuffer.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <limits>

namespace steiger
{

namespace
{

// Align each allocation up to 16 bytes. NVENC packet payloads are byte-
// aligned, but rounding to 16 keeps slab offsets cache-line friendly and
// lets the muxer treat them as if they came from posix_memalign.
constexpr std::uint32_t kAlign = 16;

// Slack at the top of the slab to absorb short-term bitrate spikes (NVENC
// CBR can briefly exceed the configured rate around scene changes).
constexpr std::uint32_t kSlackBytes = 8u * 1024u * 1024u; // 8 MB

[[nodiscard]] constexpr std::uint32_t alignUp(std::uint32_t n) noexcept
{
    return (n + kAlign - 1u) & ~(kAlign - 1u);
}

} // namespace

// ---------------------------------------------------------------------------
// Lifetime
// ---------------------------------------------------------------------------
ReplayBuffer::~ReplayBuffer() = default;

Result<void, BufferError>
ReplayBuffer::initialize(std::chrono::seconds span, std::uint32_t peakKbps)
{
    if (span.count() <= 0 || peakKbps == 0)
        return Result<void, BufferError>::err(BufferError::OutOfMemory);

    const std::uint64_t bytes =
        static_cast<std::uint64_t>(span.count()) * peakKbps * 1000ull / 8ull
        + kSlackBytes;

    std::lock_guard lock(mutex_);
    try
    {
        slab_.assign(bytes, 0u);
        slab_.shrink_to_fit(); // hand back any STL over-allocation
    }
    catch (...)
    {
        return Result<void, BufferError>::err(BufferError::OutOfMemory);
    }

    index_.clear();
    head_         = 0;
    usedBytes_    = 0;
    totalPushed_  = 0;
    totalDropped_ = 0;
    spanLimit_    = std::chrono::duration_cast<std::chrono::microseconds>(span);
    return Result<void, BufferError>::ok();
}

// ---------------------------------------------------------------------------
// push — encoder thread
// ---------------------------------------------------------------------------
void ReplayBuffer::push(EncodedPacket&& pkt) noexcept
{
    if (pkt.data == nullptr || pkt.size == 0)
        return; // RAII still releases pkt on return

    std::lock_guard lock(mutex_);

    if (slab_.empty())
        return; // not initialized

    const std::uint32_t needed = alignUp(pkt.size);

    // Packets larger than the entire slab are impossible to store. This can
    // only happen with absurd bitrate spikes (>10× configured peak) and is
    // logged as a hard drop one layer up.
    if (static_cast<std::uint64_t>(needed) > slab_.size())
    {
        ++totalDropped_;
        return;
    }

    // -------------------------------------------------------------------
    // Time-based eviction — drop anything older than spanLimit_.
    // -------------------------------------------------------------------
    if (!index_.empty() && spanLimit_.count() > 0)
    {
        const std::int64_t cutoffUsec = pkt.ptsUsec - spanLimit_.count();
        while (!index_.empty() && index_.front().ptsUsec < cutoffUsec)
            evictOldestLocked();
    }

    // -------------------------------------------------------------------
    // Wrap if the packet won't fit contiguously at head_.
    // -------------------------------------------------------------------
    if (head_ + needed > slab_.size())
    {
        const std::uint32_t padBytes =
            static_cast<std::uint32_t>(slab_.size() - head_);

        // Evict until the padding entry itself fits.
        while (usedBytes_ + padBytes > slab_.size() && !index_.empty())
            evictOldestLocked();

        if (usedBytes_ + padBytes > slab_.size())
        {
            // Slab is so small it can't even hold the padding — refuse to
            // push and keep the buffer consistent.
            ++totalDropped_;
            return;
        }

        IndexEntry pad{};
        pad.offset       = head_;
        pad.totalBytes   = padBytes;
        pad.payloadBytes = 0;
        pad.ptsUsec      = index_.empty() ? pkt.ptsUsec : index_.back().ptsUsec;
        pad.isKeyframe   = false;
        pad.isPadding    = true;
        index_.push_back(pad);
        usedBytes_ += padBytes;

        head_ = 0;
    }

    // -------------------------------------------------------------------
    // Size-based eviction — make room for the new packet.
    // -------------------------------------------------------------------
    while (usedBytes_ + needed > slab_.size() && !index_.empty())
        evictOldestLocked();

    if (usedBytes_ + needed > slab_.size())
    {
        ++totalDropped_;
        return;
    }

    // -------------------------------------------------------------------
    // Copy bytes into the slab and record the entry.
    // -------------------------------------------------------------------
    std::memcpy(slab_.data() + head_, pkt.data, pkt.size);

    IndexEntry entry{};
    entry.offset       = head_;
    entry.totalBytes   = needed;
    entry.payloadBytes = pkt.size;
    entry.ptsUsec      = pkt.ptsUsec;
    entry.dtsUsec      = pkt.dtsUsec;
    entry.durationUsec = pkt.durationUsec;
    entry.isKeyframe   = pkt.isKeyframe;
    entry.isPadding    = false;
    index_.push_back(entry);

    head_       += needed;
    usedBytes_  += needed;
    ++totalPushed_;

    // pkt's RAII releases the source pool slot when this function returns.
}

void ReplayBuffer::evictOldestLocked() noexcept
{
    if (index_.empty()) return;
    const std::uint32_t freed = index_.front().totalBytes;
    if (freed <= usedBytes_) usedBytes_ -= freed;
    else                     usedBytes_  = 0;
    index_.pop_front();
}

// ---------------------------------------------------------------------------
// snapshotLast — clip writer thread
// ---------------------------------------------------------------------------
Result<void, BufferError>
ReplayBuffer::snapshotLast(std::chrono::seconds span, PacketVisitor visit)
{
    if (!visit)
        return Result<void, BufferError>::ok();

    std::lock_guard lock(mutex_);

    if (index_.empty())
        return Result<void, BufferError>::err(BufferError::InsufficientHistory);

    // Newest real packet's pts defines the right edge of the window.
    std::int64_t newestPts = std::numeric_limits<std::int64_t>::min();
    for (auto it = index_.rbegin(); it != index_.rend(); ++it)
    {
        if (!it->isPadding) { newestPts = it->ptsUsec; break; }
    }
    if (newestPts == std::numeric_limits<std::int64_t>::min())
        return Result<void, BufferError>::err(BufferError::InsufficientHistory);

    const std::int64_t spanUsec  =
        std::chrono::duration_cast<std::chrono::microseconds>(span).count();
    const std::int64_t cutoffUsec = newestPts - spanUsec;

    // ---------------------------------------------------------------
    // Find the start of the user's window, then walk back to the
    // nearest IDR. Without an IDR the saved clip wouldn't decode.
    // ---------------------------------------------------------------
    auto startIt = index_.begin();
    while (startIt != index_.end()
           && (startIt->isPadding || startIt->ptsUsec < cutoffUsec))
    {
        ++startIt;
    }
    if (startIt == index_.end())
        return Result<void, BufferError>::err(BufferError::InsufficientHistory);

    auto keyIt = startIt;
    while (keyIt != index_.begin())
    {
        auto prev = std::prev(keyIt);
        if (prev->isPadding) break;
        if (prev->isKeyframe) { keyIt = prev; break; }
        keyIt = prev;
    }

    // If even the oldest entry in our range isn't a keyframe, search
    // forward — the clip starts slightly later than the user asked, but
    // it's always decodable.
    if (keyIt->isPadding || !keyIt->isKeyframe)
    {
        keyIt = startIt;
        while (keyIt != index_.end()
               && (keyIt->isPadding || !keyIt->isKeyframe))
        {
            ++keyIt;
        }
        if (keyIt == index_.end())
            return Result<void, BufferError>::err(BufferError::InsufficientHistory);
    }

    // ---------------------------------------------------------------
    // Emit packets in order. The view we build is non-owning — the
    // visitor must not retain it past its callback.
    // ---------------------------------------------------------------
    for (auto it = keyIt; it != index_.end(); ++it)
    {
        if (it->isPadding) continue;

        EncodedPacket view{};
        view.data         = slab_.data() + it->offset;
        view.size         = it->payloadBytes;
        view.capacity     = it->payloadBytes;
        view.ptsUsec      = it->ptsUsec;
        view.dtsUsec      = it->dtsUsec;
        view.durationUsec = it->durationUsec;
        view.isKeyframe   = it->isKeyframe;
        view.pool         = nullptr; // view-only — destructor is a no-op

        if (!visit(view))
            break;
    }

    return Result<void, BufferError>::ok();
}

// ---------------------------------------------------------------------------
// Misc
// ---------------------------------------------------------------------------
void ReplayBuffer::clear() noexcept
{
    std::lock_guard lock(mutex_);
    index_.clear();
    head_      = 0;
    usedBytes_ = 0;
}

BufferStats ReplayBuffer::stats() const noexcept
{
    std::lock_guard lock(mutex_);

    BufferStats s{};
    s.storedBytes = usedBytes_;

    std::int64_t oldest = std::numeric_limits<std::int64_t>::max();
    std::int64_t newest = std::numeric_limits<std::int64_t>::min();

    for (const auto& e : index_)
    {
        if (e.isPadding) continue;
        ++s.storedPackets;
        if (e.isKeyframe) ++s.keyframesStored;
        if (e.ptsUsec < oldest) oldest = e.ptsUsec;
        if (e.ptsUsec > newest) newest = e.ptsUsec;
    }
    s.spanUsec = (s.storedPackets > 0) ? (newest - oldest) : 0;
    return s;
}

std::uint64_t ReplayBuffer::totalDropped() const noexcept
{
    std::lock_guard lock(mutex_);
    return totalDropped_;
}

std::uint64_t ReplayBuffer::slabCapacity() const noexcept
{
    std::lock_guard lock(mutex_);
    return static_cast<std::uint64_t>(slab_.size());
}

} // namespace steiger
