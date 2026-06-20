// ---------------------------------------------------------------------------
// Views.cpp — paint logic for Recording / Clips / Settings tabs.
// ---------------------------------------------------------------------------

#include "Views.h"

#include <chrono>
#include <cstdio>
#include <cwchar>

namespace steiger::views
{

namespace
{

// ---- formatting ----------------------------------------------------------
[[nodiscard]] std::wstring formatBytes(std::uint64_t bytes)
{
    constexpr double K = 1024.0, M = 1024.0 * 1024.0, G = 1024.0 * 1024.0 * 1024.0;
    wchar_t buf[32];
    if (bytes >= G)      ::swprintf_s(buf, L"%.2f GiB",  bytes / G);
    else if (bytes >= M) ::swprintf_s(buf, L"%.1f MiB",  bytes / M);
    else if (bytes >= K) ::swprintf_s(buf, L"%.1f KiB",  bytes / K);
    else                 ::swprintf_s(buf, L"%llu B",
                                       static_cast<unsigned long long>(bytes));
    return buf;
}

[[nodiscard]] std::wstring formatDurationUs(std::int64_t usec)
{
    const auto seconds = usec / 1'000'000;
    wchar_t buf[32];
    ::swprintf_s(buf, L"%lld.%01llds",
                  static_cast<long long>(seconds),
                  static_cast<long long>((usec / 100'000) % 10));
    return buf;
}

[[nodiscard]] std::wstring formatLocalTime(std::chrono::system_clock::time_point tp)
{
    const auto t = std::chrono::system_clock::to_time_t(tp);
    std::tm lt{};
    ::localtime_s(&lt, &t);
    wchar_t buf[32];
    ::wcsftime(buf, std::size(buf), L"%Y-%m-%d  %H:%M", &lt);
    return buf;
}

[[nodiscard]] const wchar_t* presetName(EncoderPreset p) noexcept
{
    switch (p)
    {
    case EncoderPreset::Performance: return L"Performance";
    case EncoderPreset::Balanced:    return L"Balanced";
    case EncoderPreset::Quality:     return L"Quality";
    }
    return L"?";
}

[[nodiscard]] const wchar_t* codecName(EncoderCodec c) noexcept
{
    return c == EncoderCodec::HEVC ? L"HEVC (H.265)" : L"H.264";
}

[[nodiscard]] const wchar_t* resolutionName(Resolution r) noexcept
{
    switch (r)
    {
    case Resolution::P1080_60: return L"1920×1080 @ 60";
    case Resolution::P1080_30: return L"1920×1080 @ 30";
    case Resolution::P720_60:  return L"1280×720 @ 60";
    case Resolution::P720_30:  return L"1280×720 @ 30";
    }
    return L"?";
}

[[nodiscard]] inline D2D1_RECT_F inset(const D2D1_RECT_F& r, float dx, float dy)
{
    return { r.left + dx, r.top + dy, r.right - dx, r.bottom - dy };
}

void card(Renderer& r, const D2D1_RECT_F& rect, std::wstring_view title,
          std::wstring_view value, std::uint32_t valueColor = theme::kTextPrimary)
{
    r.fillRoundRect(rect, theme::kRadius, theme::kSurface);
    const auto titleRect = inset(D2D1_RECT_F{ rect.left, rect.top,
                                              rect.right,
                                              rect.top + 26.0f },
                                  12.0f, 0.0f);
    const auto valueRect = inset(D2D1_RECT_F{ rect.left, rect.top + 26.0f,
                                              rect.right, rect.bottom },
                                  12.0f, 0.0f);
    r.drawText(title, titleRect, 12.0f, D2DContext::FontWeight::Medium,
               theme::kTextSecondary);
    r.drawText(value, valueRect, 22.0f, D2DContext::FontWeight::SemiBold,
               valueColor);
}

} // namespace

// ---------------------------------------------------------------------------
// Recording tab
// ---------------------------------------------------------------------------
void drawRecordingView(Renderer& r, const D2D1_RECT_F& b, const ViewModel& vm)
{
    const float pad = theme::kPadding;

    // Big status card
    const D2D1_RECT_F status{ b.left + pad, b.top + pad,
                               b.right - pad, b.top + 90.0f };
    r.fillRoundRect(status, theme::kRadius, theme::kSurface);

    const D2D1_RECT_F dot{ status.left + 14.0f, status.top + 32.0f,
                            status.left + 28.0f, status.top + 46.0f };
    const std::uint32_t dotColor =
        vm.deviceLost      ? theme::kError
        : !vm.nvencAvailable ? theme::kError
                              : (vm.recording ? theme::kSuccess : theme::kWarn);
    r.fillRoundRect(dot, 7.0f, dotColor);

    const auto headerRect = inset(D2D1_RECT_F{ status.left + 40.0f, status.top,
                                                status.right, status.top + 40.0f },
                                   0.0f, 8.0f);
    const wchar_t* headerText =
        vm.deviceLost        ? L"GPU device lost — recovering"
        : !vm.nvencAvailable ? L"NVENC unavailable"
                              : (vm.recording ? L"Recording active" : L"Recording paused");
    r.drawText(headerText, headerRect, 18.0f, D2DContext::FontWeight::SemiBold,
               theme::kTextPrimary,
               DWRITE_TEXT_ALIGNMENT_LEADING,
               DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    const auto subRect = inset(D2D1_RECT_F{ status.left + 40.0f, status.top + 40.0f,
                                             status.right, status.bottom },
                                0.0f, 8.0f);
    r.drawText(vm.statusLine, subRect, 12.0f, D2DContext::FontWeight::Regular,
               theme::kTextSecondary,
               DWRITE_TEXT_ALIGNMENT_LEADING,
               DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // Stats row
    const float gridTop = status.bottom + pad;
    const float cardH   = 80.0f;
    const float gridW   = (b.right - b.left) - 2 * pad;
    const float cardW   = (gridW - 3 * pad) / 4.0f;

    auto cardAt = [&](int i) -> D2D1_RECT_F {
        const float x = b.left + pad + i * (cardW + pad);
        return { x, gridTop, x + cardW, gridTop + cardH };
    };

    wchar_t buf[64];

    ::swprintf_s(buf, L"%u", vm.fps);
    card(r, cardAt(0), L"Capture FPS", buf);

    ::swprintf_s(buf, L"%u", vm.bufferStats.storedPackets);
    card(r, cardAt(1), L"Packets buffered", buf);

    const auto bytes = formatBytes(vm.bufferStats.storedBytes);
    const auto cap   = formatBytes(vm.bufferCapacityBytes);
    std::wstring fill = bytes + L"  /  " + cap;
    card(r, cardAt(2), L"Buffer fill", fill);

    const auto span = formatDurationUs(vm.bufferStats.spanUsec);
    card(r, cardAt(3), L"Span retained", span);

    // Help section
    const float helpTop = gridTop + cardH + pad;
    const D2D1_RECT_F help{ b.left + pad, helpTop, b.right - pad, b.bottom - pad };
    r.fillRoundRect(help, theme::kRadius, theme::kSurface);
    const auto helpTitle = inset(D2D1_RECT_F{ help.left, help.top,
                                               help.right, help.top + 36.0f },
                                  16.0f, 0.0f);
    r.drawText(L"Quick reference", helpTitle, 14.0f,
               D2DContext::FontWeight::SemiBold, theme::kTextPrimary);

    wchar_t hk[256];
    ::swprintf_s(hk,
        L"F8  Save the last %u seconds\n"
        L"F9  Pause recording\n"
        L"F10  Resume recording",
        static_cast<unsigned>(vm.config.defaultSaveSpan));
    const auto helpBody = inset(D2D1_RECT_F{ help.left, help.top + 40.0f,
                                              help.right, help.bottom },
                                 16.0f, 12.0f);
    auto* tf = r.context().textFormat(13.0f, D2DContext::FontWeight::Regular);
    if (tf) tf->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    r.drawText(hk, helpBody, 13.0f, D2DContext::FontWeight::Regular,
               theme::kTextSecondary,
               DWRITE_TEXT_ALIGNMENT_LEADING,
               DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
}

// ---------------------------------------------------------------------------
// Clips tab
// ---------------------------------------------------------------------------
void drawClipsView(Renderer& r, const D2D1_RECT_F& b, const ViewModel& vm,
                   const ClipBrowser& browser)
{
    (void)vm;
    const float pad = theme::kPadding;

    r.fillRoundRect({ b.left + pad, b.top + pad, b.right - pad, b.bottom - pad },
                    theme::kRadius, theme::kSurface);

    const auto items = browser.items();

    if (items.empty())
    {
        const D2D1_RECT_F msg{ b.left, b.top, b.right, b.bottom };
        r.drawText(L"No clips yet. Press F8 in-game to save your first replay.",
                   msg, 14.0f, D2DContext::FontWeight::Regular,
                   theme::kTextSecondary,
                   DWRITE_TEXT_ALIGNMENT_CENTER,
                   DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        return;
    }

    const float rowH    = 48.0f;
    const float listTop = b.top + pad + 8.0f;
    const int   sel     = browser.selected();

    for (std::size_t i = 0; i < items.size(); ++i)
    {
        const float y0 = listTop + static_cast<float>(i) * rowH;
        const float y1 = y0 + rowH;
        if (y0 >= b.bottom) break;

        const D2D1_RECT_F row{ b.left + pad + 8.0f, y0,
                                b.right - pad - 8.0f, y1 - 4.0f };

        if (static_cast<int>(i) == sel)
            r.fillRoundRect(row, theme::kRadius, theme::kSurfaceHover);

        const D2D1_RECT_F nameRect{ row.left + 12.0f, row.top,
                                     row.left + 360.0f, row.bottom };
        r.drawText(items[i].displayName + L".mp4", nameRect,
                   14.0f, D2DContext::FontWeight::Medium, theme::kTextPrimary);

        const D2D1_RECT_F dateRect{ row.left + 380.0f, row.top,
                                     row.left + 580.0f, row.bottom };
        r.drawText(formatLocalTime(items[i].savedAt), dateRect,
                   12.0f, D2DContext::FontWeight::Regular,
                   theme::kTextSecondary);

        const D2D1_RECT_F sizeRect{ row.right - 100.0f, row.top,
                                     row.right - 8.0f,  row.bottom };
        r.drawText(formatBytes(items[i].sizeBytes), sizeRect,
                   12.0f, D2DContext::FontWeight::Regular,
                   theme::kTextSecondary,
                   DWRITE_TEXT_ALIGNMENT_TRAILING);
    }
}

// ---------------------------------------------------------------------------
// Settings tab
// ---------------------------------------------------------------------------
void drawSettingsView(Renderer& r, const D2D1_RECT_F& b, const ViewModel& vm)
{
    const float pad = theme::kPadding;

    const D2D1_RECT_F panel{ b.left + pad, b.top + pad,
                              b.right - pad, b.bottom - pad };
    r.fillRoundRect(panel, theme::kRadius, theme::kSurface);

    auto row = [&](int i, std::wstring_view label, std::wstring_view value) {
        const float y0 = panel.top + 16.0f + i * 36.0f;
        const D2D1_RECT_F l{ panel.left + 20.0f, y0,
                              panel.left + 240.0f, y0 + 30.0f };
        const D2D1_RECT_F v{ panel.left + 260.0f, y0,
                              panel.right - 20.0f, y0 + 30.0f };
        r.drawText(label, l, 13.0f, D2DContext::FontWeight::Regular,
                   theme::kTextSecondary);
        r.drawText(value, v, 13.0f, D2DContext::FontWeight::Medium,
                   theme::kTextPrimary);
    };

    row(0, L"Resolution",        resolutionName(vm.config.resolution));
    row(1, L"Preset",             presetName(vm.config.encoder.preset));
    row(2, L"Codec",              codecName(vm.config.encoder.codec));
    {
        wchar_t buf[16];
        ::swprintf_s(buf, L"%u kbps", vm.config.encoder.bitrateKbps);
        row(3, L"Bitrate", buf);
    }
    {
        wchar_t buf[16];
        ::swprintf_s(buf, L"%u seconds", static_cast<unsigned>(vm.config.defaultSaveSpan));
        row(4, L"Default save length", buf);
    }
    row(5, L"Clip directory", vm.config.clipDirectory.wstring());

    const D2D1_RECT_F note{ panel.left + 20.0f, panel.bottom - 56.0f,
                             panel.right - 20.0f, panel.bottom - 16.0f };
    r.drawText(L"Edit config.ini in %APPDATA%\\STEiGER Replay to change settings; "
               L"in-app editor lands in the next release.",
               note, 12.0f, D2DContext::FontWeight::Regular,
               theme::kTextDisabled);
}

} // namespace steiger::views
