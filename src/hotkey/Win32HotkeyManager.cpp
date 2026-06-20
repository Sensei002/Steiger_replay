// ---------------------------------------------------------------------------
// Win32HotkeyManager.cpp
//
// Message flow:
//   start()         spawns thread, blocks until tid_ is published
//   bind/unbind     PostThreadMessage(WM_APP_BIND/UNBIND) onto the hotkey thread
//   threadMain()    pumps GetMessage; handles WM_HOTKEY and WM_APP_*
//   stop()          PostThreadMessage(WM_QUIT) and joins
// ---------------------------------------------------------------------------

#include "Win32HotkeyManager.h"

#include "../core/ThreadName.h"

#include <Windows.h>

namespace steiger
{

namespace
{

constexpr UINT WM_APP_BIND     = WM_APP + 1; // wParam=action, lParam=encoded binding
constexpr UINT WM_APP_UNBIND   = WM_APP + 2; // wParam=action

[[nodiscard]] LPARAM encodeBinding(const HotkeyBinding& b) noexcept
{
    return static_cast<LPARAM>(
        (static_cast<std::uint64_t>(b.modifiers) << 32) | b.vk);
}

[[nodiscard]] HotkeyBinding decodeBinding(LPARAM lp) noexcept
{
    HotkeyBinding b;
    b.vk        = static_cast<std::uint32_t>(lp & 0xFFFFFFFFu);
    b.modifiers = static_cast<std::uint32_t>(
        (static_cast<std::uint64_t>(lp) >> 32) & 0xFFFFFFFFu);
    return b;
}

} // namespace

Win32HotkeyManager::~Win32HotkeyManager() { stop(); }

Result<void, HotkeyError>
Win32HotkeyManager::start(Handler handler)
{
    if (!handler) return Result<void, HotkeyError>::err(HotkeyError::InvalidBinding);
    if (running_.load()) return Result<void, HotkeyError>::ok();

    handler_ = std::move(handler);
    running_.store(true, std::memory_order_release);

    thread_ = std::thread([this] { threadMain(); });

    // Wait until the thread has published its TID — bind() needs it.
    while (running_.load() && tid_.load() == 0)
        ::Sleep(1);

    return Result<void, HotkeyError>::ok();
}

void Win32HotkeyManager::stop() noexcept
{
    if (!running_.exchange(false)) return;

    const DWORD tid = tid_.load();
    if (tid) ::PostThreadMessageW(tid, WM_QUIT, 0, 0);
    if (thread_.joinable()) thread_.join();
    tid_.store(0);
}

Result<void, HotkeyError>
Win32HotkeyManager::bind(HotkeyAction action, HotkeyBinding binding)
{
    if (!running_.load())
        return Result<void, HotkeyError>::err(HotkeyError::InternalFailure);
    {
        std::lock_guard lk(mutex_);
        bindings_[static_cast<std::size_t>(action)] = binding;
    }
    if (!::PostThreadMessageW(tid_.load(), WM_APP_BIND,
                              static_cast<WPARAM>(action),
                              encodeBinding(binding)))
        return Result<void, HotkeyError>::err(HotkeyError::InternalFailure);
    return Result<void, HotkeyError>::ok();
}

void Win32HotkeyManager::unbind(HotkeyAction action) noexcept
{
    if (!running_.load()) return;
    {
        std::lock_guard lk(mutex_);
        bindings_[static_cast<std::size_t>(action)] = HotkeyBinding{};
    }
    ::PostThreadMessageW(tid_.load(), WM_APP_UNBIND,
                         static_cast<WPARAM>(action), 0);
}

// ---------------------------------------------------------------------------
// Thread main
// ---------------------------------------------------------------------------
void Win32HotkeyManager::threadMain() noexcept
{
    win::setCurrentThreadName(L"steiger.hotkeys");
    tid_.store(::GetCurrentThreadId(), std::memory_order_release);

    auto doBind = [](HotkeyAction action, const HotkeyBinding& b) {
        // Unregister first — RegisterHotKey rejects re-use of an id.
        ::UnregisterHotKey(nullptr, static_cast<int>(action));
        if (!b.isBound()) return;
        ::RegisterHotKey(nullptr, static_cast<int>(action),
                         b.modifiers | MOD_NOREPEAT, b.vk);
    };

    MSG msg{};
    while (running_.load() && ::GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        switch (msg.message)
        {
        case WM_HOTKEY:
        {
            const auto action = static_cast<HotkeyAction>(msg.wParam);
            if (handler_) handler_(action);
            break;
        }
        case WM_APP_BIND:
        {
            const auto action = static_cast<HotkeyAction>(msg.wParam);
            doBind(action, decodeBinding(msg.lParam));
            break;
        }
        case WM_APP_UNBIND:
        {
            const auto action = static_cast<HotkeyAction>(msg.wParam);
            ::UnregisterHotKey(nullptr, static_cast<int>(action));
            break;
        }
        default:
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
            break;
        }
    }

    // Clean up any still-registered hotkeys on shutdown.
    for (int i = 0; i < 3; ++i)
        ::UnregisterHotKey(nullptr, i);
}

} // namespace steiger
