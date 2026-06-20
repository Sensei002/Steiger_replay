// ---------------------------------------------------------------------------
// MainWindow — owns the HWND, the D2D context, the tray icon, and the view
// model. The App composition root pushes pipeline state in via setViewModel,
// and the window invalidates and re-paints on the next message-loop tick.
//
// The window is a tabbed shell: Recording, Clips, Settings. Layout is custom-
// painted; no standard Win32 controls are used (consistent dark theme + brand
// color across the surface).
// ---------------------------------------------------------------------------

#pragma once

#include "ClipBrowser.h"
#include "D2DContext.h"
#include "Renderer.h"
#include "TrayIcon.h"
#include "Views.h"

#include <Windows.h>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>

namespace steiger
{

class MainWindow
{
public:
    enum class Tab : std::uint8_t { Recording = 0, Clips, Settings };

    struct Callbacks
    {
        std::function<void()>         onRequestSave;     // F8 in-app trigger
        std::function<void()>         onTogglePause;     // tray + button
        std::function<void()>         onQuitRequested;   // tray quit / WM_CLOSE
        std::function<void()>         onRefreshClips;
    };

    MainWindow()  = default;
    ~MainWindow();

    MainWindow(const MainWindow&)            = delete;
    MainWindow& operator=(const MainWindow&) = delete;

    [[nodiscard]] bool create(HINSTANCE instance, int showCmd,
                              const Callbacks& cb);

    void setViewModel(views::ViewModel vm);
    void setClipBrowser(ClipBrowser* browser) noexcept { browser_ = browser; }

    // Schedules a paint on the UI thread (cheap; coalesced by InvalidateRect).
    void requestRedraw() noexcept;

    [[nodiscard]] HWND hwnd() const noexcept { return hwnd_; }
    [[nodiscard]] Tab  currentTab() const noexcept { return tab_; }

    // Runs the standard Win32 message loop until WM_QUIT.
    int  runMessageLoop();

private:
    static LRESULT CALLBACK staticWndProc(HWND, UINT, WPARAM, LPARAM);
    LRESULT                 wndProc(UINT, WPARAM, LPARAM);

    void onPaint();
    void onResize(UINT w, UINT h);
    void onLButtonDown(int x, int y);
    void onTrayCallback(LPARAM lp);
    void onCommand(WPARAM wp);

    D2D1_RECT_F   tabRect(int idx) const noexcept;
    D2D1_RECT_F   contentRect()    const noexcept;

    HINSTANCE     instance_ = nullptr;
    HWND          hwnd_     = nullptr;
    Callbacks     cb_;
    Tab           tab_      = Tab::Recording;

    D2DContext    d2d_;
    TrayIcon      tray_;
    ClipBrowser*  browser_  = nullptr;

    std::mutex          vmMutex_;
    views::ViewModel    vm_{};
};

} // namespace steiger
