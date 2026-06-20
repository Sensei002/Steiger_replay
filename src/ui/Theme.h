// ---------------------------------------------------------------------------
// Theme — dark theme + STEiGER brand color constants.
//
// The UI is built with Win32 + Direct2D rather than Qt or a webview, both to
// keep startup under 2 s and to keep working-set well below 300 MB. All
// drawing pulls colors and metrics from this single file.
// ---------------------------------------------------------------------------

#pragma once

#include <cstdint>

namespace steiger::theme
{

// Branding ------------------------------------------------------------------
inline constexpr std::uint32_t kPrimary       = 0xFFE8202A; // ARGB — STEiGER red

// Background palette --------------------------------------------------------
inline constexpr std::uint32_t kBackground    = 0xFF101113;
inline constexpr std::uint32_t kBackgroundAlt = 0xFF17181B;
inline constexpr std::uint32_t kSurface       = 0xFF1F2125;
inline constexpr std::uint32_t kSurfaceHover  = 0xFF2A2D32;
inline constexpr std::uint32_t kDivider       = 0xFF2A2D32;

// Foreground palette --------------------------------------------------------
inline constexpr std::uint32_t kTextPrimary   = 0xFFF3F4F6;
inline constexpr std::uint32_t kTextSecondary = 0xFF9CA3AF;
inline constexpr std::uint32_t kTextDisabled  = 0xFF4B5563;

// Status --------------------------------------------------------------------
inline constexpr std::uint32_t kSuccess       = 0xFF2DBE60;
inline constexpr std::uint32_t kWarn          = 0xFFE0A82E;
inline constexpr std::uint32_t kError         = 0xFFE8202A; // same as primary

// Metrics -------------------------------------------------------------------
inline constexpr float         kRadius        = 6.0f;
inline constexpr float         kPadding       = 12.0f;
inline constexpr float         kTitleBarHeight = 36.0f;

} // namespace steiger::theme
