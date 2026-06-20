// ---------------------------------------------------------------------------
// ClipMetadata — descriptor for a saved clip.
//
// Used by both the writer (when producing the file) and the browser (when
// listing files). Persisted inline in the MP4 udta box so renaming the file
// doesn't lose the data.
// ---------------------------------------------------------------------------

#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>

namespace steiger
{

struct ClipMetadata
{
    std::filesystem::path path;
    std::wstring          displayName;

    std::chrono::system_clock::time_point savedAt{};
    std::chrono::milliseconds             duration{};

    std::uint32_t width        = 0;
    std::uint32_t height       = 0;
    std::uint32_t frameRate    = 0;
    std::uint32_t bitrateKbps  = 0;

    std::uint64_t sizeBytes    = 0;

    std::wstring  sourceTitle;  // window title at save time, if available
};

} // namespace steiger
