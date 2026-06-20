// ---------------------------------------------------------------------------
// MainWindow.cpp
//
// Layout (top to bottom):
//   * title bar (system non-client; we render content in the client area)
//   * tab strip — 3 fixed tabs, brand-coloured underline on active
//   * content   — view-specific paint routine
//   * status bar — single-line message + version
// ---------------------------------------------------------------------------

#include "MainWindow.h"

#include "../core/ThreadName.h"

namespace steiger
{

namespace
{

constexpr wchar_t kClass[]   = L"STEiGER.Replay.MainWindow.V2";
constexpr wchar_t kTitle[]   = L"STEiGER Replay";

constexpr float kTabStripHeight = 44.0f;
constexpr float kStatusHeight   = 28.0f;
constexpr float kTabWidth       = 140.0f;

const wchar_t* tabLabel(MainWindow::Tab t) noexcept
{
    switch (t)
    {
    case MainWindow::Tab::Recording: return L"Recording";
    case MainWindow::Tab::Clips:     return L"Clips";
    case MainWindow::Tab::Settings:  return L"Settings";
    }
    return L"";
}

} // namespace

MainWindow::~MainWindow()
{
    tray_.remove();
    d2d_.shutdown();
    if (hwnd_) ::DestroyWindow(hwnd_);
}

bool MainWindow::create(HINSTANCE instance, int showCmd, const Callbacks& cb)
{
    instance_ = instance;
    cb_       = cb;

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = &MainWindow::staticWndProc;
    wc.hInstance     = instance;
    wc.hCursor       = ::LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;     // we paint everything
    wc.lpszClassName = kClass;
    wc.hIcon         = ::LoadIconW(instance, MAKEINTRESOURCEW(101));
    wc.hIconSm       = wc.hIcon;
    if (!::RegisterClassExW(&wc) && ::GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return false;

    hwnd_ = ::CreateWindowExW(
        0, kClass, kTitle,
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, 1000, 640,
        nullptr, nullptr, instance, this);
    if (!hwnd_) return false;

    if (!d2d_.initialize(hwnd_)) return false;

    tray_.install(hwnd_, ::LoadIconW(instance, MAKEINTRESOURCEW(101)),
                   L"STEiGER Replay");
    tray_.setOnShow([this] {
        ::ShowWindow(hwnd_, SW_SHOW);
        ::SetForegroundWindow(hwnd_);
    });
    tray_.setOnPause([this] { if (cb_.onTogglePause) cb_.onTogglePause(); });
    tray_.setOnQuit([this]  { if (cb_.onQuitRequested) cb_.onQuitRequested(); });

    ::ShowWindow(hwnd_, showCmd);
    ::UpdateWindow(hwnd_);
    return true;
}

void MainWindow::setViewModel(views::ViewModel vm)
{
    {
        std::lock_guard lk(vmMutex_);
        vm_ = std::move(vm);
    }
    requestRedraw();
}

void MainWindow::requestRedraw() noexcept
{
    if (hwnd_) ::InvalidateRect(hwnd_, nullptr, FALSE);
}

int MainWindow::runMessageLoop()
{
    MSG msg{};
    while (::GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        ::TranslateMessage(&msg);
        ::DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}

// ---------------------------------------------------------------------------
LRESULT CALLBACK MainWindow::staticWndProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    MainWindow* self = nullptr;
    if (m == WM_NCCREATE)
    {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(l);
        self = static_cast<MainWindow*>(cs->lpCreateParams);
        self->hwnd_ = h;
        ::SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    else
    {
        self = reinterpret_cast<MainWindow*>(::GetWindowLongPtrW(h, GWLP_USERDATA));
    }
    if (self) return self->wndProc(m, w, l);
    return ::DefWindowProcW(h, m, w, l);
}

LRESULT MainWindow::wndProc(UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == TrayIcon::callbackMessage()) { onTrayCallback(lp); return 0; }

    switch (msg)
    {
    case WM_PAINT:          onPaint();                                       return 0;
    case WM_ERASEBKGND:                                                       return 1;
    case WM_SIZE:           onResize(LOWORD(lp), HIWORD(lp)); requestRedraw(); return 0;
    case WM_LBUTTONDOWN:    onLButtonDown(LOWORD(lp), HIWORD(lp));           return 0;
    case WM_COMMAND:        onCommand(wp);                                   return 0;
    case WM_KEYDOWN:
        if (wp == VK_F5) { if (cb_.onRefreshClips) cb_.onRefreshClips(); requestRedraw(); }
        return 0;
    case WM_CLOSE:
        // Minimize to tray rather than exit; explicit quit is via tray menu.
        ::ShowWindow(hwnd_, SW_HIDE);
        return 0;
    case WM_DESTROY:
        ::PostQuitMessage(0);
        return 0;
    case WM_DPICHANGED:
    {
        const RECT* r = reinterpret_cast<const RECT*>(lp);
        ::SetWindowPos(hwnd_, nullptr, r->left, r->top,
                       r->right - r->left, r->bottom - r->top,
                       SWP_NOZORDER | SWP_NOACTIVATE);
        d2d_.shutdown();
        d2d_.initialize(hwnd_);
        requestRedraw();
        return 0;
    }
    default:
        return ::DefWindowProcW(hwnd_, msg, wp, lp);
    }
}

// ---------------------------------------------------------------------------
// Painting
// ---------------------------------------------------------------------------
void MainWindow::onPaint()
{
    PAINTSTRUCT ps{};
    ::BeginPaint(hwnd_, &ps);

    auto* rt = d2d_.rt();
    if (!rt) { ::EndPaint(hwnd_, &ps); return; }

    rt->BeginDraw();
    Renderer r(d2d_);
    r.clear(theme::kBackground);

    RECT rc{};
    ::GetClientRect(hwnd_, &rc);
    const float W = static_cast<float>(rc.right);
    const float H = static_cast<float>(rc.bottom);

    // ----- Tab strip -----
    r.fillRect({ 0, 0, W, kTabStripHeight }, theme::kBackgroundAlt);
    for (int i = 0; i < 3; ++i)
    {
        const auto t = static_cast<Tab>(i);
        const auto tr = tabRect(i);

        const bool active = (t == tab_);
        const std::uint32_t color = active ? theme::kTextPrimary : theme::kTextSecondary;
        r.drawText(tabLabel(t), tr, 14.0f,
                    active ? D2DContext::FontWeight::SemiBold
                            : D2DContext::FontWeight::Medium,
                    color,
                    DWRITE_TEXT_ALIGNMENT_CENTER,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        if (active)
        {
            const D2D1_RECT_F bar{ tr.left + 24.0f, kTabStripHeight - 3.0f,
                                    tr.right - 24.0f, kTabStripHeight };
            r.fillRect(bar, theme::kPrimary);
        }
    }
    r.fillRect({ 0, kTabStripHeight, W, kTabStripHeight + 1.0f },
               theme::kDivider);

    // Brand chip on the right
    const D2D1_RECT_F chip{ W - 130.0f, 8.0f, W - 16.0f, kTabStripHeight - 8.0f };
    r.fillRoundRect(chip, 14.0f, theme::kPrimary);
    r.drawText(L"STEiGER", chip, 12.0f, D2DContext::FontWeight::SemiBold,
               0xFFFFFFFF,
               DWRITE_TEXT_ALIGNMENT_CENTER,
               DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // ----- Content -----
    views::ViewModel localVm;
    { std::lock_guard lk(vmMutex_); localVm = vm_; }

    const auto cr = contentRect();
    switch (tab_)
    {
    case Tab::Recording: views::drawRecordingView(r, cr, localVm); break;
    case Tab::Clips:
        if (browser_) views::drawClipsView(r, cr, localVm, *browser_);
        break;
    case Tab::Settings:  views::drawSettingsView(r, cr, localVm); break;
    }

    // ----- Status bar -----
    r.fillRect({ 0, H - kStatusHeight, W, H }, theme::kBackgroundAlt);
    r.fillRect({ 0, H - kStatusHeight, W, H - kStatusHeight + 1.0f },
               theme::kDivider);

    const D2D1_RECT_F statusLeft{ 16.0f, H - kStatusHeight, W - 200.0f, H };
    r.drawText(localVm.statusLine, statusLeft, 11.0f,
               D2DContext::FontWeight::Regular, theme::kTextSecondary);

    const D2D1_RECT_F statusRight{ W - 200.0f, H - kStatusHeight, W - 16.0f, H };
    r.drawText(L"v0.1.0", statusRight, 11.0f,
               D2DContext::FontWeight::Regular, theme::kTextDisabled,
               DWRITE_TEXT_ALIGNMENT_TRAILING);

    HRESULT hr = rt->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET)
    {
        d2d_.shutdown();
        d2d_.initialize(hwnd_);
    }
    ::EndPaint(hwnd_, &ps);
}

void MainWindow::onResize(UINT w, UINT h)
{
    d2d_.resize(w, h);
}

void MainWindow::onLButtonDown(int x, int y)
{
    // Tab strip click
    if (y < kTabStripHeight)
    {
        for (int i = 0; i < 3; ++i)
        {
            const auto r = tabRect(i);
            if (x >= r.left && x <= r.right)
            {
                tab_ = static_cast<Tab>(i);
                if (tab_ == Tab::Clips && cb_.onRefreshClips) cb_.onRefreshClips();
                requestRedraw();
                return;
            }
        }
    }

    // Clip row click
    if (tab_ == Tab::Clips && browser_)
    {
        const auto cr = contentRect();
        if (x >= cr.left && x <= cr.right && y >= cr.top && y <= cr.bottom)
        {
            const float rowH    = 48.0f;
            const float listTop = cr.top + theme::kPadding + 8.0f;
            const int   idx     = static_cast<int>((y - listTop) / rowH);
            browser_->setSelected(idx);
            requestRedraw();
        }
    }
}

void MainWindow::onTrayCallback(LPARAM lp)
{
    tray_.onCallback(lp);
}

void MainWindow::onCommand(WPARAM wp)
{
    (void)wp; // reserved for future button IDs
}

D2D1_RECT_F MainWindow::tabRect(int idx) const noexcept
{
    const float x = 16.0f + idx * kTabWidth;
    return { x, 0.0f, x + kTabWidth, kTabStripHeight };
}

D2D1_RECT_F MainWindow::contentRect() const noexcept
{
    RECT rc{};
    ::GetClientRect(hwnd_, &rc);
    return { 0.0f, kTabStripHeight + 1.0f,
             static_cast<float>(rc.right),
             static_cast<float>(rc.bottom) - kStatusHeight };
}

} // namespace steiger
