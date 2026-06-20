// ---------------------------------------------------------------------------
// Config.cpp — persistence via the Win32 INI APIs.
//
// The Config struct's comment says JSON; in practice WritePrivateProfileString
// / GetPrivateProfileString is the right tool for ~20 well-typed settings
// — zero dependencies, hand-editable by users, atomic when the OS flushes.
// File lives at %APPDATA%\STEiGER Replay\config.ini.
// ---------------------------------------------------------------------------

#include "Config.h"

#include "../platform/WindowsUtils.h"

#include <Windows.h>
#include <ShlObj.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

namespace steiger
{

namespace
{

constexpr wchar_t kSectionRec[]      = L"recording";
constexpr wchar_t kSectionStorage[]  = L"storage";
constexpr wchar_t kSectionHotkeys[]  = L"hotkeys";
constexpr wchar_t kSectionRuntime[]  = L"runtime";

[[nodiscard]] std::filesystem::path configPath()
{
    PWSTR raw = nullptr;
    if (FAILED(::SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &raw)))
        return {};
    std::filesystem::path p(raw);
    ::CoTaskMemFree(raw);
    auto dir = p / L"STEiGER Replay";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir / L"config.ini";
}

[[nodiscard]] std::filesystem::path defaultClipDir()
{
    PWSTR raw = nullptr;
    if (FAILED(::SHGetKnownFolderPath(FOLDERID_Videos, 0, nullptr, &raw)))
        return {};
    std::filesystem::path p(raw);
    ::CoTaskMemFree(raw);
    return p / L"STEiGER Replay";
}

// ---- typed get / put helpers ----------------------------------------------
void putU32(const wchar_t* sec, const wchar_t* key, std::uint32_t v,
            const std::wstring& path)
{
    wchar_t buf[16]; ::swprintf_s(buf, L"%u", v);
    ::WritePrivateProfileStringW(sec, key, buf, path.c_str());
}

void putStr(const wchar_t* sec, const wchar_t* key, const std::wstring& v,
            const std::wstring& path)
{
    ::WritePrivateProfileStringW(sec, key, v.c_str(), path.c_str());
}

void putBool(const wchar_t* sec, const wchar_t* key, bool v,
             const std::wstring& path)
{
    ::WritePrivateProfileStringW(sec, key, v ? L"1" : L"0", path.c_str());
}

[[nodiscard]] std::uint32_t getU32(const wchar_t* sec, const wchar_t* key,
                                    std::uint32_t def,
                                    const std::wstring& path)
{
    return static_cast<std::uint32_t>(
        ::GetPrivateProfileIntW(sec, key, static_cast<INT>(def), path.c_str()));
}

[[nodiscard]] std::wstring getStr(const wchar_t* sec, const wchar_t* key,
                                  const std::wstring& def,
                                  const std::wstring& path)
{
    std::array<wchar_t, 1024> buf{};
    ::GetPrivateProfileStringW(sec, key, def.c_str(),
                               buf.data(), static_cast<DWORD>(buf.size()),
                               path.c_str());
    return std::wstring(buf.data());
}

[[nodiscard]] bool getBool(const wchar_t* sec, const wchar_t* key, bool def,
                           const std::wstring& path)
{
    return getU32(sec, key, def ? 1u : 0u, path) != 0u;
}

[[nodiscard]] Resolution parseResolution(std::uint32_t v) noexcept
{
    switch (v)
    {
    case 0: return Resolution::P1080_60;
    case 1: return Resolution::P1080_30;
    case 2: return Resolution::P720_60;
    case 3: return Resolution::P720_30;
    default: return Resolution::P1080_60;
    }
}

[[nodiscard]] ReplayLengthSeconds parseSpan(std::uint32_t v) noexcept
{
    switch (v)
    {
    case 15: return ReplayLengthSeconds::Sec15;
    case 30: return ReplayLengthSeconds::Sec30;
    case 60: return ReplayLengthSeconds::Sec60;
    case 90: return ReplayLengthSeconds::Sec90;
    case 120: return ReplayLengthSeconds::Sec120;
    default: return ReplayLengthSeconds::Sec60;
    }
}

} // namespace

Config Config::loadOrDefault()
{
    Config c{};
    const auto path  = configPath().wstring();
    if (path.empty()) { c.clipDirectory = defaultClipDir(); return c; }

    // recording
    c.resolution               = parseResolution(
        getU32(kSectionRec, L"resolution", 0, path));
    c.encoder.preset           = static_cast<EncoderPreset>(
        getU32(kSectionRec, L"preset", 0, path));
    c.encoder.codec            = static_cast<EncoderCodec>(
        getU32(kSectionRec, L"codec", 0, path));
    c.encoder.rateControl      = static_cast<RateControl>(
        getU32(kSectionRec, L"rate_control", 0, path));
    c.encoder.bitrateKbps      = getU32(kSectionRec, L"bitrate_kbps", 12000, path);
    c.encoder.gopLengthFrames  = getU32(kSectionRec, L"gop_frames", 60, path);
    c.encoder.bFrames          = static_cast<std::uint8_t>(
        getU32(kSectionRec, L"b_frames", 0, path));
    c.defaultSaveSpan = parseSpan(getU32(kSectionRec, L"save_span_sec", 60, path));
    c.bufferSpan      = parseSpan(getU32(kSectionRec, L"buffer_span_sec", 120, path));

    // storage
    std::wstring clipDirStr = getStr(kSectionStorage, L"clip_dir", L"", path);
    c.clipDirectory =
        clipDirStr.empty() ? defaultClipDir() : std::filesystem::path(clipDirStr);
    c.maxClipsRetained     = getU32(kSectionStorage, L"max_clips",   200,   path);
    c.maxClipDirMegabytes  = getU32(kSectionStorage, L"max_dir_mb",  20480, path);

    // hotkeys
    c.saveReplay.vk          = getU32(kSectionHotkeys, L"save_vk",     0x77, path);
    c.saveReplay.modifiers   = getU32(kSectionHotkeys, L"save_mods",   0,    path);
    c.pauseRecord.vk         = getU32(kSectionHotkeys, L"pause_vk",    0x78, path);
    c.pauseRecord.modifiers  = getU32(kSectionHotkeys, L"pause_mods",  0,    path);
    c.resumeRecord.vk        = getU32(kSectionHotkeys, L"resume_vk",   0x79, path);
    c.resumeRecord.modifiers = getU32(kSectionHotkeys, L"resume_mods", 0,    path);

    // runtime
    c.startMinimized           = getBool(kSectionRuntime, L"start_minimized",  false, path);
    c.launchAtLogin            = getBool(kSectionRuntime, L"launch_at_login",  false, path);
    c.pauseOnFullscreenLoss    = getBool(kSectionRuntime, L"pause_on_focus",   false, path);

    return c;
}

bool Config::save() const
{
    const auto path = configPath().wstring();
    if (path.empty()) return false;

    putU32(kSectionRec, L"resolution",   static_cast<std::uint32_t>(resolution), path);
    putU32(kSectionRec, L"preset",       static_cast<std::uint32_t>(encoder.preset), path);
    putU32(kSectionRec, L"codec",        static_cast<std::uint32_t>(encoder.codec), path);
    putU32(kSectionRec, L"rate_control", static_cast<std::uint32_t>(encoder.rateControl), path);
    putU32(kSectionRec, L"bitrate_kbps", encoder.bitrateKbps,     path);
    putU32(kSectionRec, L"gop_frames",   encoder.gopLengthFrames, path);
    putU32(kSectionRec, L"b_frames",     encoder.bFrames,         path);
    putU32(kSectionRec, L"save_span_sec",   static_cast<std::uint32_t>(defaultSaveSpan), path);
    putU32(kSectionRec, L"buffer_span_sec", static_cast<std::uint32_t>(bufferSpan), path);

    putStr(kSectionStorage, L"clip_dir",   clipDirectory.wstring(),  path);
    putU32(kSectionStorage, L"max_clips",  maxClipsRetained,         path);
    putU32(kSectionStorage, L"max_dir_mb", maxClipDirMegabytes,      path);

    putU32(kSectionHotkeys, L"save_vk",     saveReplay.vk,          path);
    putU32(kSectionHotkeys, L"save_mods",   saveReplay.modifiers,   path);
    putU32(kSectionHotkeys, L"pause_vk",    pauseRecord.vk,         path);
    putU32(kSectionHotkeys, L"pause_mods",  pauseRecord.modifiers,  path);
    putU32(kSectionHotkeys, L"resume_vk",   resumeRecord.vk,        path);
    putU32(kSectionHotkeys, L"resume_mods", resumeRecord.modifiers, path);

    putBool(kSectionRuntime, L"start_minimized", startMinimized,         path);
    putBool(kSectionRuntime, L"launch_at_login", launchAtLogin,          path);
    putBool(kSectionRuntime, L"pause_on_focus",  pauseOnFullscreenLoss,  path);

    // Force write-through to disk.
    ::WritePrivateProfileStringW(nullptr, nullptr, nullptr, path.c_str());
    return true;
}

} // namespace steiger
