// ---------------------------------------------------------------------------
// WindowsUtils — small Windows-only helpers shared across modules.
//
// Kept intentionally header-only and dependency-free so any subsystem can
// include it without dragging in COM or WinRT headers it doesn't need.
// ---------------------------------------------------------------------------

#pragma once

#include <Windows.h>
#include <cstdint>
#include <string>
#include <string_view>

namespace steiger::win
{

// QueryPerformanceFrequency — cached after first call. Stable on Win10+.
[[nodiscard]] inline std::int64_t qpcFrequency() noexcept
{
    static const std::int64_t freq = []() noexcept {
        LARGE_INTEGER f{};
        ::QueryPerformanceFrequency(&f);
        return f.QuadPart ? f.QuadPart : 1;
    }();
    return freq;
}

[[nodiscard]] inline std::int64_t qpcNow() noexcept
{
    LARGE_INTEGER c{};
    ::QueryPerformanceCounter(&c);
    return c.QuadPart;
}

// QPC ticks → 100-ns units. Matches what WGC's SystemRelativeTime returns
// so capture-source implementations can converge on a single timestamp basis.
[[nodiscard]] inline std::int64_t qpcToHns(std::int64_t qpc) noexcept
{
    constexpr std::int64_t kHnsPerSecond = 10'000'000;
    const std::int64_t freq = qpcFrequency();
    // Split to avoid 64-bit overflow on long-running sessions.
    const std::int64_t seconds = qpc / freq;
    const std::int64_t remainder = qpc % freq;
    return seconds * kHnsPerSecond + (remainder * kHnsPerSecond) / freq;
}

// HRESULT-as-bool — keeps call sites short without throwing.
[[nodiscard]] inline bool ok(HRESULT hr) noexcept { return SUCCEEDED(hr); }

// UTF-16 ↔ UTF-8 for logging only — not on the hot path.
[[nodiscard]] inline std::string toUtf8(std::wstring_view w)
{
    if (w.empty()) return {};
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()),
                                        nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<std::size_t>(n), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()),
                          out.data(), n, nullptr, nullptr);
    return out;
}

[[nodiscard]] inline std::wstring toUtf16(std::string_view s)
{
    if (s.empty()) return {};
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                                        nullptr, 0);
    std::wstring out(static_cast<std::size_t>(n), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                          out.data(), n);
    return out;
}

// HMONITOR that contains hwnd, or the primary monitor when hwnd is null/invalid.
[[nodiscard]] inline HMONITOR monitorForWindowOrPrimary(HWND hwnd) noexcept
{
    if (hwnd && ::IsWindow(hwnd))
        return ::MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY);
    return ::MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
}

} // namespace steiger::win
