// ---------------------------------------------------------------------------
// TexturePool.cpp
// ---------------------------------------------------------------------------

#include "TexturePool.h"

#include <d3d11.h>

namespace steiger
{

TexturePool::~TexturePool() { shutdown(); }

bool TexturePool::initialize(ID3D11Device* device,
                              std::uint32_t width,
                              std::uint32_t height,
                              DXGI_FORMAT   format,
                              std::uint32_t count)
{
    if (!device || width == 0 || height == 0 || count == 0)
        return false;

    shutdown();

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width              = width;
    desc.Height             = height;
    desc.MipLevels          = 1;
    desc.ArraySize          = 1;
    desc.Format             = format;
    desc.SampleDesc.Count   = 1;
    desc.SampleDesc.Quality = 0;
    desc.Usage              = D3D11_USAGE_DEFAULT;
    // SHADER_RESOURCE so a future preview / NVENC can sample it; RENDER_TARGET
    // so the (optional) CSC shader can write into it; the BIND_RENDER_TARGET
    // flag also makes NVENC's registered-resource path happy with BGRA.
    desc.BindFlags          = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    desc.CPUAccessFlags     = 0;
    desc.MiscFlags          = 0;

    textures_.reserve(count);
    free_.reserve(count);

    for (std::uint32_t i = 0; i < count; ++i)
    {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
        if (FAILED(device->CreateTexture2D(&desc, nullptr, tex.GetAddressOf())))
        {
            shutdown();
            return false;
        }
        textures_.push_back(std::move(tex));
        free_.push_back(i);
    }

    width_  = width;
    height_ = height;
    return true;
}

void TexturePool::shutdown() noexcept
{
    std::lock_guard lock(mutex_);
    textures_.clear();
    free_.clear();
    width_  = 0;
    height_ = 0;
}

std::optional<CaptureFrame> TexturePool::acquire() noexcept
{
    std::uint32_t slot = 0;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
    {
        std::lock_guard lock(mutex_);
        if (free_.empty())
            return std::nullopt;
        slot = free_.back();
        free_.pop_back();
        tex = textures_[slot];   // ComPtr copy; raises refcount briefly
    }

    CaptureFrame frame;
    frame.texture  = std::move(tex);
    frame.width    = width_;
    frame.height   = height_;
    frame.pool     = this;
    frame.poolSlot = slot;
    return frame;
}

void TexturePool::returnSlot(std::uint32_t slot) noexcept
{
    std::lock_guard lock(mutex_);
    if (slot < textures_.size())
        free_.push_back(slot);
}

std::uint32_t TexturePool::freeCount() const noexcept
{
    std::lock_guard lock(mutex_);
    return static_cast<std::uint32_t>(free_.size());
}

} // namespace steiger
