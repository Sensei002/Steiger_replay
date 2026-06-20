// ---------------------------------------------------------------------------
// FileLogger — ILogger implementation.
//
// Producer side (any thread): briefly locks a mutex, pushes a small Entry
// onto an in-memory queue, signals the flusher. No file I/O on the call site.
//
// Consumer side: one low-priority worker thread drains the queue, formats
// each line as `[YYYY-MM-DD HH:MM:SS.mmm] [LEVEL] [thread] message`, and
// appends to %LOCALAPPDATA%\STEiGER Replay\logs\steiger-YYYYMMDD.log.
//
// The log file rotates by calendar day. Old logs are not auto-deleted in
// Phase 6 (the retention prune is a small Phase 7 job).
// ---------------------------------------------------------------------------

#pragma once

#include "Logger.h"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace steiger
{

class FileLogger final : public ILogger
{
public:
    FileLogger();
    ~FileLogger() override;

    FileLogger(const FileLogger&)            = delete;
    FileLogger& operator=(const FileLogger&) = delete;

    // Creates the log directory and starts the flush thread. If the directory
    // is unwritable, the logger silently degrades to in-memory only (still
    // accepts log() calls, just never persists).
    bool start();

    void log(LogLevel level, std::string_view msg) noexcept override;
    void setLevel(LogLevel level) noexcept override;
    [[nodiscard]] LogLevel level() const noexcept override;

    [[nodiscard]] const std::filesystem::path& directory() const noexcept { return logDir_; }

private:
    struct Entry
    {
        LogLevel    level;
        std::string text;
        std::uint64_t threadId;
        std::int64_t  qpc;
    };

    void                     flushLoop() noexcept;
    [[nodiscard]] std::filesystem::path pathForToday() const;

    std::atomic<LogLevel>    level_{LogLevel::Info};
    std::atomic<bool>        running_{false};

    std::mutex               mutex_;
    std::condition_variable  cv_;
    std::deque<Entry>        queue_;

    std::thread              worker_;
    std::filesystem::path    logDir_;
};

} // namespace steiger
