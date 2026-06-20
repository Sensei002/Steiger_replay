// ---------------------------------------------------------------------------
// CaptureFrame.cpp — out-of-line release() so the header doesn't need to
// include TexturePool.h (avoids a cycle: TexturePool.h needs CaptureFrame).
// ---------------------------------------------------------------------------

#include "CaptureFrame.h"
#include "TexturePool.h"

namespace steiger
{

void CaptureFrame::release() noexcept
{
    if (pool != nullptr)
    {
        pool->returnSlot(poolSlot);
        pool = nullptr;
    }
    texture.Reset();
}

} // namespace steiger
