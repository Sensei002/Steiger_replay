// ---------------------------------------------------------------------------
// ClipBrowser.cpp
// ---------------------------------------------------------------------------

#include "ClipBrowser.h"

#include <algorithm>
#include <chrono>
#include <system_error>

namespace steiger
{

namespace
{

[[nodiscard]] std::chrono::system_clock::time_point
toSysTime(const std::filesystem::file_time_type& ftt) noexcept
{
    // C++20 file_clock → system_clock via clock_cast in MSVC ≥ 19.31.
    return std::chrono::clock_cast<std::chrono::system_clock>(ftt);
}

} // namespace

void ClipBrowser::setDirectory(std::filesystem::path dir)
{
    {
        std::lock_guard lk(mutex_);
        dir_ = std::move(dir);
    }
    refresh();
}

void ClipBrowser::refresh()
{
    std::filesystem::path dir;
    { std::lock_guard lk(mutex_); dir = dir_; }

    if (dir.empty()) return;
    std::error_code ec;
    if (!std::filesystem::exists(dir, ec)) return;

    std::vector<ClipMetadata> next;
    next.reserve(64);

    for (auto it = std::filesystem::directory_iterator(dir, ec);
         !ec && it != std::filesystem::directory_iterator(); it.increment(ec))
    {
        const auto& p = it->path();
        if (p.extension() != L".mp4") continue;

        ClipMetadata m{};
        m.path        = p;
        m.displayName = p.stem().wstring();
        std::error_code e2;
        m.sizeBytes   = static_cast<std::uint64_t>(
            std::filesystem::file_size(p, e2));
        if (e2) m.sizeBytes = 0;

        auto ft = std::filesystem::last_write_time(p, e2);
        if (!e2) m.savedAt = toSysTime(ft);

        next.push_back(std::move(m));
    }

    std::sort(next.begin(), next.end(),
              [](const ClipMetadata& a, const ClipMetadata& b) {
                  return a.savedAt > b.savedAt;
              });

    {
        std::lock_guard lk(mutex_);
        items_ = std::move(next);
        if (selected_ >= static_cast<int>(items_.size()))
            selected_ = items_.empty() ? -1 : 0;
    }
}

std::vector<ClipMetadata> ClipBrowser::items() const
{
    std::lock_guard lk(mutex_);
    return items_;
}

std::size_t ClipBrowser::count() const noexcept
{
    std::lock_guard lk(mutex_);
    return items_.size();
}

void ClipBrowser::setSelected(int idx) noexcept
{
    std::lock_guard lk(mutex_);
    if (items_.empty()) { selected_ = -1; return; }
    if (idx < 0) idx = 0;
    if (idx >= static_cast<int>(items_.size())) idx = static_cast<int>(items_.size()) - 1;
    selected_ = idx;
}

} // namespace steiger
