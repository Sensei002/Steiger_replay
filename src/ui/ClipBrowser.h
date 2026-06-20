// ---------------------------------------------------------------------------
// ClipBrowser — enumerates saved clips in a directory.
//
// Phase 6 scope:
//   * Sorted by modification time, newest first
//   * Reads filesystem metadata only (no thumbnail decode)
//   * Refresh on demand (after a successful save, or user-pressed F5)
//
// Thumbnails, hover preview, and delete-with-confirm land in Phase 7.
// ---------------------------------------------------------------------------

#pragma once

#include "../clip/ClipMetadata.h"

#include <filesystem>
#include <mutex>
#include <vector>

namespace steiger
{

class ClipBrowser
{
public:
    ClipBrowser() = default;

    void setDirectory(std::filesystem::path dir);

    // Re-scans the directory. Cheap (one FindFirstFile sweep).
    void refresh();

    // Snapshot of the current list. Copy is intentional — caller renders
    // without holding the browser's mutex.
    [[nodiscard]] std::vector<ClipMetadata> items() const;

    [[nodiscard]] std::size_t count() const noexcept;

    // Sets the selected index (clamped to range). UI rendering reads this
    // to highlight the row; double-click triggers open-in-shell.
    void               setSelected(int idx) noexcept;
    [[nodiscard]] int  selected() const noexcept { return selected_; }

private:
    mutable std::mutex          mutex_;
    std::filesystem::path       dir_;
    std::vector<ClipMetadata>   items_;
    int                         selected_ = -1;
};

} // namespace steiger
