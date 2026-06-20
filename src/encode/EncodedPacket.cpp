// ---------------------------------------------------------------------------
// EncodedPacket.cpp — out-of-line release() so the header doesn't have to
// pull in PacketPool.h.
// ---------------------------------------------------------------------------

#include "EncodedPacket.h"
#include "PacketPool.h"

namespace steiger
{

void EncodedPacket::release() noexcept
{
    if (pool != nullptr)
    {
        pool->returnSlot(poolSlot);
        pool = nullptr;
    }
    data = nullptr;
    size = 0;
}

} // namespace steiger
