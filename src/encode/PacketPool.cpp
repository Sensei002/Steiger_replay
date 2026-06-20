// ---------------------------------------------------------------------------
// PacketPool.cpp
// ---------------------------------------------------------------------------

#include "PacketPool.h"

#include <cstddef>

namespace steiger
{

PacketPool::~PacketPool() { shutdown(); }

bool PacketPool::initialize(std::uint32_t slotBytes, std::uint32_t slotCount)
{
    if (slotBytes == 0 || slotCount == 0)
        return false;

    shutdown();

    try
    {
        backing_.resize(static_cast<std::size_t>(slotBytes) * slotCount);
    }
    catch (...)
    {
        return false;
    }

    free_.reserve(slotCount);
    for (std::uint32_t i = 0; i < slotCount; ++i)
        free_.push_back(i);

    slotBytes_ = slotBytes;
    slotCount_ = slotCount;
    return true;
}

void PacketPool::shutdown() noexcept
{
    std::lock_guard lock(mutex_);
    backing_.clear();
    backing_.shrink_to_fit();
    free_.clear();
    free_.shrink_to_fit();
    slotBytes_ = 0;
    slotCount_ = 0;
}

std::optional<EncodedPacket> PacketPool::acquire() noexcept
{
    std::uint32_t slot = 0;
    {
        std::lock_guard lock(mutex_);
        if (free_.empty())
            return std::nullopt;
        slot = free_.back();
        free_.pop_back();
    }

    EncodedPacket p;
    p.data     = backing_.data() + static_cast<std::size_t>(slot) * slotBytes_;
    p.size     = 0;
    p.capacity = slotBytes_;
    p.pool     = this;
    p.poolSlot = slot;
    return p;
}

void PacketPool::returnSlot(std::uint32_t slot) noexcept
{
    std::lock_guard lock(mutex_);
    if (slot < slotCount_)
        free_.push_back(slot);
}

std::uint32_t PacketPool::freeCount() const noexcept
{
    std::lock_guard lock(mutex_);
    return static_cast<std::uint32_t>(free_.size());
}

} // namespace steiger
