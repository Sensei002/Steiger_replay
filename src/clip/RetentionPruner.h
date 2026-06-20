// ---------------------------------------------------------------------------
// RetentionPruner — bounds clip-directory size by deleting the oldest files.
//
// Two independent limits are enforced; whichever bites first decides what
// gets deleted:
//   * maxCount   — keep at most N files (oldest dropped first).
//   * maxBytes   — keep total size at or below B bytes.
//
// "Oldest" means smallest last-write-time. We never touch files outside of
// the configured directory and we only consider `.mp4` regular files; a
// stray `.part` from an interrupted save is left alone (it'll be cleaned by
// the muxer's rename-after-finalize path or by the user).
//
// Runs synchronously on the caller's thread. The expected invocation sites
// are (a) once at startup, and (b) immediately after each successful save —
// neither is latency-sensitive enough to need a worker thread, and serial
// execution avoids file-system races with concurrent save/mux operations.
// ---------------------------------------------------------------------------

#pragma once

#include <cstdint>
#include <filesystem>

namespace steiger
{

class ILogger;

struct RetentionPolicy
{
    // Hard caps. Use UINT32_MAX / UINT64_MAX to disable a dimension.
    std::uint32_t maxCount = 200;
    std::uint64_t maxBytes = 0;     // 0 = disabled
};

struct RetentionReport
{
    std::uint32_t filesDeleted   = 0;
    std::uint64_t bytesReclaimed = 0;
    std::uint32_t scanned        = 0;
};

class RetentionPruner
{
public:
    // logger may be null. The pruner never throws — IO errors are logged
    // (when a logger is present) and surfaced in the returned report.
    static RetentionReport prune(const std::filesystem::path& dir,
                                  const RetentionPolicy& policy,
                                  ILogger* logger = nullptr) noexcept;
};

} // namespace steiger
