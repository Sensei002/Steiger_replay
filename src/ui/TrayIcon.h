// ---------------------------------------------------------------------------
// TrayIcon — minimize-to-tray + right-click menu.
//
// Posts a registered window message (kCallbackMsg) for any tray event; the
// MainWindow translates it into menu/show/quit actions. This keeps tray
// concerns out of the main WndProc.
// ---------------------------------------------------------------------------

#pragma once

#include <Windows.h>
#include <shellapi.h>

#include <cstdint>
#include <functional>

namespace steiger
{

class TrayIcon
{
public:
    using Action = std::function<void()>;

    TrayIcon()  = default;
    ~TrayIcon() { remove(); }

    TrayIcon(const TrayIcon&)            = delete;
    TrayIcon& operator=(const TrayIcon&) = delete;

    [[nodiscard]] bool install(HWND owner, HICON icon, const wchar_t* tooltip);
    void               remove() noexcept;

    void               setTooltip(const wchar_t* tooltip) noexcept;

    // Called by MainWindow when WM_TRAY_CALLBACK fires.
    void onCallback(LPARAM lp);

    void setOnShow(Action a)  { onShow_  = std::move(a); }
    void setOnPause(Action a) { onPause_ = std::move(a); }
    void setOnQuit(Action a)  { onQuit_  = std::move(a); }

    [[nodiscard]] static UINT callbackMessage() noexcept { return kCallbackMsg; }

private:
    static constexpr UINT kCallbackMsg = WM_APP + 100;

    enum MenuId : UINT { IdShow = 1, IdPause = 2, IdQuit = 3 };

    NOTIFYICONDATAW nid_{};
    bool            installed_ = false;

    Action          onShow_;
    Action          onPause_;
    Action          onQuit_;
};

} // namespace steiger
