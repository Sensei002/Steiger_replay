// ---------------------------------------------------------------------------
// HotkeyBinding — a single global hotkey: virtual-key + modifier mask.
//
// vk is a Windows VK_* code (e.g. VK_F8 = 0x77). modifiers is a bitfield of
// MOD_ALT / MOD_CONTROL / MOD_SHIFT / MOD_WIN as used by RegisterHotKey.
//
// 0 in vk means "unbound" — pause/resume can be left unbound without
// disabling the rest of the hotkey set.
// ---------------------------------------------------------------------------

#pragma once

#include <cstdint>

namespace steiger
{

struct HotkeyBinding
{
    std::uint32_t vk        = 0;  // Windows virtual-key code
    std::uint32_t modifiers = 0;  // MOD_* bitfield

    [[nodiscard]] constexpr bool isBound() const noexcept { return vk != 0; }

    [[nodiscard]] friend constexpr bool
    operator==(const HotkeyBinding& a, const HotkeyBinding& b) noexcept
    {
        return a.vk == b.vk && a.modifiers == b.modifiers;
    }
};

} // namespace steiger
