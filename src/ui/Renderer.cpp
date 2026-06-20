// ---------------------------------------------------------------------------
// Renderer.cpp
// ---------------------------------------------------------------------------

#include "Renderer.h"

namespace steiger
{

void Renderer::clear(std::uint32_t argb)
{
    auto* rt = ctx_.rt();
    if (!rt) return;
    const float a = ((argb >> 24) & 0xFF) / 255.0f;
    const float r = ((argb >> 16) & 0xFF) / 255.0f;
    const float g = ((argb >> 8)  & 0xFF) / 255.0f;
    const float b = ( argb        & 0xFF) / 255.0f;
    rt->Clear(D2D1::ColorF(r, g, b, a));
}

void Renderer::fillRect(const D2D1_RECT_F& r, std::uint32_t argb)
{
    if (auto* rt = ctx_.rt(); auto* b = ctx_.brush(argb)) rt->FillRectangle(r, b);
}

void Renderer::fillRoundRect(const D2D1_RECT_F& r, float radius, std::uint32_t argb)
{
    if (auto* rt = ctx_.rt(); auto* b = ctx_.brush(argb))
        rt->FillRoundedRectangle(D2D1::RoundedRect(r, radius, radius), b);
}

void Renderer::strokeRect(const D2D1_RECT_F& r, std::uint32_t argb, float thickness)
{
    if (auto* rt = ctx_.rt(); auto* b = ctx_.brush(argb))
        rt->DrawRectangle(r, b, thickness);
}

void Renderer::strokeRoundRect(const D2D1_RECT_F& r, float radius,
                                std::uint32_t argb, float thickness)
{
    if (auto* rt = ctx_.rt(); auto* b = ctx_.brush(argb))
        rt->DrawRoundedRectangle(D2D1::RoundedRect(r, radius, radius), b, thickness);
}

void Renderer::drawText(std::wstring_view text, const D2D1_RECT_F& rect,
                         float pixelSize,
                         D2DContext::FontWeight weight,
                         std::uint32_t argb,
                         DWRITE_TEXT_ALIGNMENT halign,
                         DWRITE_PARAGRAPH_ALIGNMENT valign)
{
    auto* rt = ctx_.rt();
    auto* tf = ctx_.textFormat(pixelSize, weight);
    auto* br = ctx_.brush(argb);
    if (!rt || !tf || !br) return;

    tf->SetTextAlignment(halign);
    tf->SetParagraphAlignment(valign);
    tf->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);

    rt->DrawTextW(text.data(), static_cast<UINT32>(text.size()),
                  tf, rect, br, D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

} // namespace steiger
