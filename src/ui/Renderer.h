// ---------------------------------------------------------------------------
// Renderer — high-level paint primitives over D2DContext.
//
// Routine: filled rounded rects, stroked rects, text in a layout rect.
// Nothing here owns state — the renderer is a thin facade and instances are
// cheap to construct inside WM_PAINT.
// ---------------------------------------------------------------------------

#pragma once

#include "D2DContext.h"
#include "Theme.h"

#include <d2d1.h>

#include <cstdint>
#include <string_view>

namespace steiger
{

class Renderer
{
public:
    explicit Renderer(D2DContext& ctx) noexcept : ctx_(ctx) {}

    void clear(std::uint32_t argb);

    void fillRect(const D2D1_RECT_F& r, std::uint32_t argb);
    void fillRoundRect(const D2D1_RECT_F& r, float radius, std::uint32_t argb);
    void strokeRect(const D2D1_RECT_F& r, std::uint32_t argb, float thickness = 1.0f);
    void strokeRoundRect(const D2D1_RECT_F& r, float radius, std::uint32_t argb,
                         float thickness = 1.0f);

    // Draws text inside `rect`. The text format is keyed by size + weight.
    void drawText(std::wstring_view text, const D2D1_RECT_F& rect,
                  float pixelSize,
                  D2DContext::FontWeight weight,
                  std::uint32_t argb,
                  DWRITE_TEXT_ALIGNMENT halign     = DWRITE_TEXT_ALIGNMENT_LEADING,
                  DWRITE_PARAGRAPH_ALIGNMENT valign = DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    [[nodiscard]] D2DContext& context() noexcept { return ctx_; }

private:
    D2DContext& ctx_;
};

} // namespace steiger
