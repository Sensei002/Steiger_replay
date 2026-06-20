// ---------------------------------------------------------------------------
// RetentionPruner.cpp
// ---------------------------------------------------------------------------

#include "RetentionPruner.h"

#include "../core/Logger.h"

#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <system_error>
#include <vector>

namespace steiger
{

namespace
{

struct Entry
{
    std::filesystem::path             path;
    std::uint64_t                     size;
    std::filesystem::file_time_type   mtime;
};

void logf(ILogger* lg, LogLevel lv, const char* fmt, ...) noexcept
{
    if (!lg) return;
    char buf[512];
    va_list a; va_start(a, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, a);
    va_end(a);
    lg->log(lv, buf);
}

} // namespace

RetentionReport
RetentionPruner::prune(const std::filesystem::path& dir,
                        const RetentionPolicy& policy,
                        ILogger* logger) noexcept
{
    RetentionReport report{};

    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec))
        return report;

    // Disabled in both dimensions — nothing to do.
    const bool countLimited = (policy.maxCount != UINT32_MAX);
    const bool bytesLimited = (policy.maxBytes != 0);
    if (!countLimited && !bytesLimited)
        return report;

    std::vector<Entry> entries;
    entries.reserve(64);

    std::uint64_t totalBytes = 0;
    for (const auto& de : std::filesystem::directory_iterator(dir, ec))
    {
        if (ec) break;
        if (!de.is_regular_file(ec)) continue;

        auto path = de.path();
        if (path.extension() != ".mp4") continue; // skip .part / unrelated

        const auto sz = static_cast<std::uint64_t>(de.file_size(ec));
        if (ec) { ec.clear(); continue; }

        const auto mt = de.last_write_time(ec);
        if (ec) { ec.clear(); continue; }

        entries.push_back(Entry{ std::move(path), sz, mt });
        totalBytes += sz;
    }
    report.scanned = static_cast<std::uint32_t>(entries.size());

    // Sort oldest first.
    std::sort(entries.begin(), entries.end(),
              [](const Entry& a, const Entry& b) { return a.mtime < b.mtime; });

    auto pop = [&](const char* reason) {
        if (entries.empty()) return false;
        const auto& victim = entries.front();
        std::error_code rmEc;
        if (std::filesystem::remove(victim.path, rmEc))
        {
            report.filesDeleted   += 1;
            report.bytesReclaimed += victim.size;
            totalBytes            -= std::min(totalBytes, victim.size);
            logf(logger, LogLevel::Info, "Retention prune (%s): removed %ls (%llu bytes)",
                 reason, victim.path.c_str(),
                 static_cast<unsigned long long>(victim.size));
        }
        else
        {
            logf(logger, LogLevel::Warn, "Retention prune: failed to remove %ls (%s)",
                 victim.path.c_str(), rmEc.message().c_str());
        }
        entries.erase(entries.begin());
        return true;
    };

    while (countLimited && entries.size() > policy.maxCount)
        if (!pop("count")) break;

    while (bytesLimited && totalBytes > policy.maxBytes)
        if (!pop("size")) break;

    return report;
}

} // namespace steiger
