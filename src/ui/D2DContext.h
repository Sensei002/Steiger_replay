// ---------------------------------------------------------------------------
// D2DContext — owns the per-window Direct2D and DirectWrite handles.
//
// One HwndRenderTarget binds to the main window; on WM_SIZE we resize it
// instead of recreating. On WM_DPICHANGED we recreate text formats so glyph
// hinting stays correct.
//
// Brushes are cached as solid-color SCBs keyed by ARGB to avoid repeated
// allocation during paint. Brushes are tiny — the cache stays small.
// ---------------------------------------------------------------------------

#pragma once

#include <Windows.h>
#include <d2d1_1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <cstdint>
#include <string_view>
#include <unordered_map>

namespace steiger
{

class D2DContext
{
public:
    D2DContext()  = default;
    ~D2DContext() = default;

    D2DContext(const D2DContext&)            = delete;
    D2DContext& operator=(const D2DContext&) = delete;

    [[nodiscard]] bool initialize(HWND hwnd);
    void               shutdown() noexcept;

    void               resize(UINT width, UINT height) noexcept;

    [[nodiscard]] ID2D1HwndRenderTarget* rt()  const noexcept { return rt_.Get(); }
    [[nodiscard]] IDWriteFactory*        dw()  const noexcept { return dwrite_.Get(); }

    // Solid-color brush cache. Returns a non-owning pointer; lifetime is
    // tied to the render target (caller must not retain across recreate).
    [[nodiscard]] ID2D1SolidColorBrush*  brush(std::uint32_t argb);

    // Pre-built text formats, cached by size+weight.
    enum class FontWeight : std::uint8_t { Regular, Medium, SemiBold, Bold };
    [[nodiscard]] IDWriteTextFormat* textFormat(float pixelSize, FontWeight weight);

    [[nodiscard]] float dpiScale() const noexcept { return dpiScale_; }

private:
    bool createDeviceResources(HWND hwnd);
    void clearCaches() noexcept;

    Microsoft::WRL::ComPtr<ID2D1Factory1>          factory_;
    Microsoft::WRL::ComPtr<IDWriteFactory>         dwrite_;
    Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget>  rt_;

    std::unordered_map<std::uint32_t,
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>> brushes_;

    struct FormatKey { std::uint32_t pixelSizeQ4; std::uint8_t weight; };
    struct FormatKeyHash { std::size_t operator()(FormatKey k) const noexcept
        { return (std::size_t(k.pixelSizeQ4) << 8) | k.weight; } };
    struct FormatKeyEq   { bool operator()(FormatKey a, FormatKey b) const noexcept
        { return a.pixelSizeQ4 == b.pixelSizeQ4 && a.weight == b.weight; } };

    std::unordered_map<FormatKey,
        Microsoft::WRL::ComPtr<IDWriteTextFormat>, FormatKeyHash, FormatKeyEq>
        formats_;

    HWND  hwnd_     = nullptr;
    float dpiScale_ = 1.0f;
};

} // namespace steiger
