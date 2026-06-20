// ---------------------------------------------------------------------------
// TexturePool — fixed-size pool of D3D11 BGRA8 textures.
//
// Capture sources receive screen content into pool textures rather than
// allocating fresh ones each frame. Allocating an ID3D11Texture2D at 60 Hz
// hits the DXGI heap manager and creates GPU memory pressure on the GTX 950;
// pooling eliminates both costs entirely.
//
// Lifetime:
//   * On startup: pool creates `count` identically-sized textures.
//   * Per frame: capture source calls acquire() → optional<CaptureFrame>.
//     If all slots are busy (encoder backed up), acquire returns nullopt and
//     the source drops the frame — strictly preferable to blocking the WGC
//     worker thread (which would stall every window in the user's session).
//   * When the CaptureFrame goes out of scope (encoder/buffer done with it),
//     ~CaptureFrame → release() → pool::returnSlot(). The texture stays
//     alive in the pool, ready for the next frame.
//
// Concurrency:
//   * acquire() and returnSlot() can be called from different threads.
//   * Guarded by a single small mutex (no allocation, no allocation-free
//     queue gymnastics — the contention domain is two threads max).
// ---------------------------------------------------------------------------

#pragma once

#include "CaptureFrame.h"

#include <cstdint>
#include <mutex>
#include <optional>
#include <vector>
#include <wrl/client.h>

struct ID3D11Device;
struct ID3D11Texture2D;
enum DXGI_FORMAT;

namespace steiger
{

class TexturePool
{
public:
    TexturePool() = default;
    ~TexturePool();

    TexturePool(const TexturePool&)            = delete;
    TexturePool& operator=(const TexturePool&) = delete;

    // Allocates `count` textures of the given size/format. `count` should be
    // (encoder pipeline depth + 1) — typically 3 or 4. Returns false on the
    // first allocation that fails (and frees what it already built).
    [[nodiscard]] bool initialize(ID3D11Device* device,
                                   std::uint32_t width,
                                   std::uint32_t height,
                                   DXGI_FORMAT   format,
                                   std::uint32_t count);

    // Empties the pool and releases the textures.
    void shutdown() noexcept;

    // Returns a frame referencing a free pool texture, or nullopt if every
    // slot is in flight. Capture sources fill in timestamp/sequence after
    // calling this.
    [[nodiscard]] std::optional<CaptureFrame> acquire() noexcept;

    // Called by CaptureFrame::release() when a frame is dropped or consumed.
    void returnSlot(std::uint32_t slot) noexcept;

    [[nodiscard]] std::uint32_t size()      const noexcept { return static_cast<std::uint32_t>(textures_.size()); }
    [[nodiscard]] std::uint32_t freeCount() const noexcept;
    [[nodiscard]] std::uint32_t width()     const noexcept { return width_;  }
    [[nodiscard]] std::uint32_t height()    const noexcept { return height_; }

private:
    mutable std::mutex mutex_;
    std::vector<Microsoft::WRL::ComPtr<ID3D11Texture2D>> textures_;
    std::vector<std::uint32_t>                            free_;
    std::uint32_t width_  = 0;
    std::uint32_t height_ = 0;
};

} // namespace steiger
