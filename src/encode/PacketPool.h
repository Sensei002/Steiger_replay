// ---------------------------------------------------------------------------
// PacketPool — fixed-size pool of byte buffers for NVENC scratch output.
//
// Each "slot" is a contiguous region of `slotBytes` bytes carved out of a
// single arena. Acquiring a slot does no allocation; returning it does no
// free. This keeps the encoder's hot path off the CRT heap entirely.
//
// Sizing:
//   * slotBytes  = upper bound on a single NVENC bitstream packet for the
//                  configured resolution/bitrate. ~256 KB covers 1080p60
//                  at 20 Mbps with margin; bigger packets are a sign of
//                  configuration error and get dropped one level up.
//   * slotCount  = encoder pipeline depth + 1 typically. The encoder hands
//                  the packet to the ReplayBuffer which copies into its
//                  slab and immediately destroys (returning the slot), so
//                  even a small slotCount holds up under back-pressure.
//
// Lifetime: the pool's arena outlives every slot it hands out. Returning a
// slot after the pool has shut down is undefined; in practice the
// ReplayBuffer copies + releases on the same thread before shutdown, so
// this is structurally impossible.
// ---------------------------------------------------------------------------

#pragma once

#include "EncodedPacket.h"

#include <cstdint>
#include <mutex>
#include <optional>
#include <vector>

namespace steiger
{

class PacketPool
{
public:
    PacketPool() = default;
    ~PacketPool();

    PacketPool(const PacketPool&)            = delete;
    PacketPool& operator=(const PacketPool&) = delete;

    [[nodiscard]] bool initialize(std::uint32_t slotBytes,
                                   std::uint32_t slotCount);
    void               shutdown() noexcept;

    // Returns an empty packet whose `data` points into the pool's arena, or
    // nullopt if every slot is in flight. Caller fills in size/pts/etc.
    [[nodiscard]] std::optional<EncodedPacket> acquire() noexcept;

    // Called by EncodedPacket::release() when a pooled packet is destroyed.
    void returnSlot(std::uint32_t slot) noexcept;

    [[nodiscard]] std::uint32_t slotBytes() const noexcept { return slotBytes_; }
    [[nodiscard]] std::uint32_t slotCount() const noexcept { return slotCount_; }
    [[nodiscard]] std::uint32_t freeCount() const noexcept;

private:
    mutable std::mutex mutex_;
    std::vector<std::uint8_t>   backing_;
    std::vector<std::uint32_t>  free_;
    std::uint32_t slotBytes_ = 0;
    std::uint32_t slotCount_ = 0;
};

} // namespace steiger
