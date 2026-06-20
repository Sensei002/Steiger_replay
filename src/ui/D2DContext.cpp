// ---------------------------------------------------------------------------
// D2DContext.cpp
// ---------------------------------------------------------------------------

#include "D2DContext.h"

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")

namespace steiger
{

namespace
{

[[nodiscard]] D2D1_COLOR_F toColor(std::uint32_t argb) noexcept
{
    const float a = ((argb >> 24) & 0xFF) / 255.0f;
    const float r = ((argb >> 16) & 0xFF) / 255.0f;
    const float g = ((argb >> 8)  & 0xFF) / 255.0f;
    const float b = ( argb        & 0xFF) / 255.0f;
    return D2D1::ColorF(r, g, b, a);
}

[[nodiscard]] DWRITE_FONT_WEIGHT toDwriteWeight(D2DContext::FontWeight w) noexcept
{
    switch (w)
    {
    case D2DContext::FontWeight::Regular:  return DWRITE_FONT_WEIGHT_REGULAR;
    case D2DContext::FontWeight::Medium:   return DWRITE_FONT_WEIGHT_MEDIUM;
    case D2DContext::FontWeight::SemiBold: return DWRITE_FONT_WEIGHT_SEMI_BOLD;
    case D2DContext::FontWeight::Bold:     return DWRITE_FONT_WEIGHT_BOLD;
    }
    return DWRITE_FONT_WEIGHT_REGULAR;
}

} // namespace

bool D2DContext::initialize(HWND hwnd)
{
    hwnd_ = hwnd;

    D2D1_FACTORY_OPTIONS opts{};
    if (FAILED(::D2D1CreateFactory(
            D2D1_FACTORY_TYPE_SINGLE_THREADED,
            __uuidof(ID2D1Factory1), &opts,
            reinterpret_cast<void**>(factory_.GetAddressOf()))))
        return false;

    if (FAILED(::DWriteCreateFactory(
            DWRITE_FACTORY_TYPE_SHARED,
            __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(dwrite_.GetAddressOf()))))
        return false;

    return createDeviceResources(hwnd);
}

bool D2DContext::createDeviceResources(HWND hwnd)
{
    RECT rc{};
    ::GetClientRect(hwnd, &rc);

    const UINT dpi = ::GetDpiForWindow(hwnd);
    dpiScale_      = dpi ? (dpi / 96.0f) : 1.0f;

    const D2D1_SIZE_U sz = D2D1::SizeU(
        static_cast<UINT>(std::max<LONG>(1, rc.right  - rc.left)),
        static_cast<UINT>(std::max<LONG>(1, rc.bottom - rc.top)));

    const auto rtProps =
        D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            static_cast<float>(dpi), static_cast<float>(dpi));

    const auto hwndProps =
        D2D1::HwndRenderTargetProperties(
            hwnd, sz, D2D1_PRESENT_OPTIONS_NONE);

    rt_.Reset();
    if (FAILED(factory_->CreateHwndRenderTarget(rtProps, hwndProps, rt_.GetAddressOf())))
        return false;

    rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    return true;
}

void D2DContext::shutdown() noexcept
{
    clearCaches();
    rt_.Reset();
    dwrite_.Reset();
    factory_.Reset();
}

void D2DContext::resize(UINT width, UINT height) noexcept
{
    if (!rt_) return;
    if (width == 0 || height == 0) return;
    if (FAILED(rt_->Resize(D2D1::SizeU(width, height))))
    {
        // Device-loss recovery: rebuild target and caches.
        clearCaches();
        rt_.Reset();
        createDeviceResources(hwnd_);
    }
}

void D2DContext::clearCaches() noexcept
{
    brushes_.clear();
    formats_.clear();
}

ID2D1SolidColorBrush* D2DContext::brush(std::uint32_t argb)
{
    auto it = brushes_.find(argb);
    if (it != brushes_.end()) return it->second.Get();
    if (!rt_) return nullptr;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> b;
    if (FAILED(rt_->CreateSolidColorBrush(toColor(argb), b.GetAddressOf())))
        return nullptr;
    auto raw = b.Get();
    brushes_.emplace(argb, std::move(b));
    return raw;
}

IDWriteTextFormat* D2DContext::textFormat(float pixelSize, FontWeight weight)
{
    FormatKey k{ static_cast<std::uint32_t>(pixelSize * 16.0f + 0.5f),
                 static_cast<std::uint8_t>(weight) };
    auto it = formats_.find(k);
    if (it != formats_.end()) return it->second.Get();

    Microsoft::WRL::ComPtr<IDWriteTextFormat> f;
    if (FAILED(dwrite_->CreateTextFormat(
            L"Segoe UI",
            nullptr,
            toDwriteWeight(weight),
            DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,
            pixelSize,
            L"en-us",
            f.GetAddressOf())))
        return nullptr;

    auto raw = f.Get();
    formats_.emplace(k, std::move(f));
    return raw;
}

} // namespace steiger
