// ---------------------------------------------------------------------------
// Config — user-visible application settings.
//
// Persisted as a small JSON file in %APPDATA%\STEiGER Replay\config.json.
// Subsystems receive a const-ref snapshot at construction; live edits go
// through Config::apply() which copies-on-write and republishes.
//
// Defaults are tuned for the i5-4460 / GTX 950 / 8GB RAM target machine:
//   * 1080p60 capture (downscaled if monitor differs)
//   * NVENC H.264 — Performance preset
//   * 60-second buffer  -> ~360 MB GPU memory pool at 10 Mbps (encoded)
// ---------------------------------------------------------------------------

#pragma once

#include "../encode/EncoderConfig.h"
#include "../hotkey/HotkeyBinding.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace steiger
{

enum class Resolution : unsigned char
{
    P1080_60,
    P1080_30,
    P720_60,
    P720_30,
};

enum class ReplayLengthSeconds : unsigned char
{
    Sec15  = 15,
    Sec30  = 30,
    Sec60  = 60,
    Sec90  = 90,
    Sec120 = 120,
};

struct Config
{
    // --- recording ---------------------------------------------------------
    Resolution           resolution      = Resolution::P1080_60;
    EncoderConfig        encoder         = EncoderConfig::performanceDefault();
    ReplayLengthSeconds  defaultSaveSpan = ReplayLengthSeconds::Sec60;

    // Maximum span the circular buffer ever holds; clip-save reads a window
    // out of this. Always >= the largest user-selectable save span.
    ReplayLengthSeconds  bufferSpan      = ReplayLengthSeconds::Sec120;

    // --- storage -----------------------------------------------------------
    std::filesystem::path clipDirectory; // default: %USERPROFILE%\Videos\STEiGER Replay
    std::uint32_t         maxClipsRetained = 200;

    // Soft cap on aggregate clip-directory size, in megabytes. 0 disables
    // size-based pruning (only the count cap applies). Default 20 GB —
    // enough for ~600 60-second clips at the Performance preset.
    std::uint32_t         maxClipDirMegabytes = 20480;

    // --- hotkeys -----------------------------------------------------------
    HotkeyBinding saveReplay   { /*vk=*/ 0x77 /*VK_F8*/,  /*mods=*/0 };
    HotkeyBinding pauseRecord  { /*vk=*/ 0x78 /*VK_F9*/,  /*mods=*/0 };
    HotkeyBinding resumeRecord { /*vk=*/ 0x79 /*VK_F10*/, /*mods=*/0 };

    // --- runtime knobs -----------------------------------------------------
    bool startMinimized  = false;
    bool launchAtLogin   = false;
    bool pauseOnFullscreenLoss = false;

    // ---------------------------------------------------------------------
    // Persistence
    // ---------------------------------------------------------------------
    static Config loadOrDefault();        // reads %APPDATA% file, falls back to defaults
    [[nodiscard]] bool save() const;      // atomic write via temp + rename
};

} // namespace steiger
