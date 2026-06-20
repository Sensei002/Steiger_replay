// ---------------------------------------------------------------------------
// Win32HotkeyManager — global hotkeys via RegisterHotKey on a message-only
// window that runs on its own thread.
//
// Why a dedicated thread:
//   * RegisterHotKey hotkeys post WM_HOTKEY to the thread that registered them.
//     Registering on the UI thread would tie hotkey latency to UI message
//     processing — a stuck render would delay saves.
//   * The hotkey thread does nothing but pump messages and forward to the
//     user handler. The handler itself runs on this thread; the handler
//     implementation should post work to wherever it needs to run.
// ---------------------------------------------------------------------------

#pragma once

#include "IHotkeyManager.h"

#include <Windows.h>

#include <atomic>
#include <mutex>
#include <thread>

namespace steiger
{

class Win32HotkeyManager final : public IHotkeyManager
{
public:
    Win32HotkeyManager()  = default;
    ~Win32HotkeyManager() override;

    Win32HotkeyManager(const Win32HotkeyManager&)            = delete;
    Win32HotkeyManager& operator=(const Win32HotkeyManager&) = delete;

    Result<void, HotkeyError> start(Handler handler) override;
    void                      stop() noexcept override;

    Result<void, HotkeyError> bind(HotkeyAction action,
                                    HotkeyBinding binding) override;
    void unbind(HotkeyAction action) noexcept override;

private:
    void                      threadMain() noexcept;

    Handler                   handler_;
    std::thread               thread_;
    std::atomic<DWORD>        tid_{0};
    std::atomic<bool>         running_{false};

    std::mutex                mutex_;
    HotkeyBinding             bindings_[3]{};   // indexed by HotkeyAction
};

} // namespace steiger
