// ---------------------------------------------------------------------------
// IHotkeyManager — global hotkey registration.
//
// Phase 6 implementation registers hotkeys via RegisterHotKey on a hidden
// message-only window. The message thread is dedicated so a busy UI thread
// can never block a save-replay press.
//
// Hotkeys must remain global — they fire even while the user is in fullscreen
// exclusive games. RegisterHotKey is sufficient for this on Windows 10/11
// outside of UWP / protected content windows.
// ---------------------------------------------------------------------------

#pragma once

#include "HotkeyBinding.h"
#include "../core/Result.h"

#include <cstdint>
#include <functional>

namespace steiger
{

enum class HotkeyAction : std::uint8_t
{
    SaveReplay,
    PauseRecording,
    ResumeRecording,
};

enum class HotkeyError : std::uint8_t
{
    None,
    AlreadyRegisteredBySomeoneElse,
    InvalidBinding,
    InternalFailure,
};

class IHotkeyManager
{
public:
    using Handler = std::function<void(HotkeyAction)>;

    virtual ~IHotkeyManager() = default;

    virtual Result<void, HotkeyError> start(Handler handler) = 0;
    virtual void                      stop() noexcept = 0;

    // Rebinds at runtime — returns the *first* binding that conflicts so the
    // settings UI can highlight it.
    virtual Result<void, HotkeyError> bind(HotkeyAction action,
                                            HotkeyBinding binding) = 0;

    virtual void unbind(HotkeyAction action) noexcept = 0;
};

} // namespace steiger
