// ---------------------------------------------------------------------------
// TrayIcon.cpp
// ---------------------------------------------------------------------------

#include "TrayIcon.h"

#include <cstring>

namespace steiger
{

bool TrayIcon::install(HWND owner, HICON icon, const wchar_t* tooltip)
{
    if (installed_) return true;

    std::memset(&nid_, 0, sizeof(nid_));
    nid_.cbSize           = sizeof(nid_);
    nid_.hWnd             = owner;
    nid_.uID              = 1;
    nid_.uFlags           = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid_.uCallbackMessage = kCallbackMsg;
    nid_.hIcon            = icon;
    if (tooltip) wcsncpy_s(nid_.szTip, tooltip, _TRUNCATE);

    if (!::Shell_NotifyIconW(NIM_ADD, &nid_)) return false;

    nid_.uVersion = NOTIFYICON_VERSION_4;
    ::Shell_NotifyIconW(NIM_SETVERSION, &nid_);

    installed_ = true;
    return true;
}

void TrayIcon::remove() noexcept
{
    if (!installed_) return;
    ::Shell_NotifyIconW(NIM_DELETE, &nid_);
    installed_ = false;
}

void TrayIcon::setTooltip(const wchar_t* tooltip) noexcept
{
    if (!installed_ || !tooltip) return;
    nid_.uFlags = NIF_TIP;
    wcsncpy_s(nid_.szTip, tooltip, _TRUNCATE);
    ::Shell_NotifyIconW(NIM_MODIFY, &nid_);
}

void TrayIcon::onCallback(LPARAM lp)
{
    const UINT event = LOWORD(lp);
    switch (event)
    {
    case WM_LBUTTONUP:
    case NIN_SELECT:
        if (onShow_) onShow_();
        break;

    case WM_RBUTTONUP:
    case WM_CONTEXTMENU:
    {
        POINT pt{};
        ::GetCursorPos(&pt);

        HMENU menu = ::CreatePopupMenu();
        ::AppendMenuW(menu, MF_STRING, IdShow,  L"Show STEiGER Replay");
        ::AppendMenuW(menu, MF_STRING, IdPause, L"Pause / Resume recording");
        ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        ::AppendMenuW(menu, MF_STRING, IdQuit,  L"Quit");

        // Required for popup menus to dismiss on click-outside.
        ::SetForegroundWindow(nid_.hWnd);

        const UINT cmd = ::TrackPopupMenu(menu,
            TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
            pt.x, pt.y, 0, nid_.hWnd, nullptr);
        ::DestroyMenu(menu);

        switch (cmd)
        {
        case IdShow:  if (onShow_)  onShow_();  break;
        case IdPause: if (onPause_) onPause_(); break;
        case IdQuit:  if (onQuit_)  onQuit_();  break;
        default: break;
        }
        break;
    }
    default:
        break;
    }
}

} // namespace steiger
