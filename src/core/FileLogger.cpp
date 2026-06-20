// ---------------------------------------------------------------------------
// FileLogger.cpp
// ---------------------------------------------------------------------------

#include "FileLogger.h"

#include "ThreadName.h"
#include "../platform/WindowsUtils.h"

#include <Windows.h>
#include <ShlObj.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>

namespace steiger
{

namespace
{

constexpr std::size_t kQueueSoftLimit = 8192;  // drop trace/debug beyond this

[[nodiscard]] const char* levelTag(LogLevel l) noexcept
{
    switch (l)
    {
    case LogLevel::Trace: return "TRACE";
    case LogLevel::Debug: return "DEBUG";
    case LogLevel::Info:  return "INFO ";
    case LogLevel::Warn:  return "WARN ";
    case LogLevel::Error: return "ERROR";
    case LogLevel::Fatal: return "FATAL";
    }
    return "?    ";
}

[[nodiscard]] std::filesystem::path localAppDataDir()
{
    PWSTR pathRaw = nullptr;
    if (FAILED(::SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &pathRaw)))
        return {};
    std::filesystem::path p(pathRaw);
    ::CoTaskMemFree(pathRaw);
    return p / L"STEiGER Replay" / L"logs";
}

[[nodiscard]] std::string formatTimestamp(std::int64_t qpc)
{
    // qpc is QPC ticks; convert to wall clock via system time.
    (void)qpc;
    SYSTEMTIME st{};
    ::GetLocalTime(&st);
    char buf[32];
    std::snprintf(buf, sizeof(buf),
                  "%04u-%02u-%02u %02u:%02u:%02u.%03u",
                  st.wYear, st.wMonth, st.wDay,
                  st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    return buf;
}

} // namespace

FileLogger::FileLogger() = default;

FileLogger::~FileLogger()
{
    running_.store(false, std::memory_order_release);
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
}

bool FileLogger::start()
{
    logDir_ = localAppDataDir();
    if (!logDir_.empty())
    {
        std::error_code ec;
        std::filesystem::create_directories(logDir_, ec);
        if (ec) logDir_.clear();
    }

    running_.store(true, std::memory_order_release);
    worker_ = std::thread([this] { flushLoop(); });
    return true;
}

void FileLogger::setLevel(LogLevel level) noexcept
{
    level_.store(level, std::memory_order_relaxed);
}

LogLevel FileLogger::level() const noexcept
{
    return level_.load(std::memory_order_relaxed);
}

void FileLogger::log(LogLevel level, std::string_view msg) noexcept
{
    if (level < level_.load(std::memory_order_relaxed)) return;

    Entry e;
    e.level    = level;
    e.text.assign(msg.data(), msg.size());
    e.threadId = static_cast<std::uint64_t>(::GetCurrentThreadId());
    e.qpc      = win::qpcNow();

    {
        std::lock_guard lk(mutex_);
        if (queue_.size() >= kQueueSoftLimit && level < LogLevel::Warn)
            return;                                  // back-pressure drop
        try { queue_.push_back(std::move(e)); } catch (...) { return; }
    }
    cv_.notify_one();
}

std::filesystem::path FileLogger::pathForToday() const
{
    if (logDir_.empty()) return {};
    SYSTEMTIME st{};
    ::GetLocalTime(&st);
    wchar_t name[64];
    ::swprintf_s(name, L"steiger-%04u%02u%02u.log",
                 st.wYear, st.wMonth, st.wDay);
    return logDir_ / name;
}

void FileLogger::flushLoop() noexcept
{
    win::setCurrentThreadName(L"steiger.logger");
    ::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);

    std::ofstream out;
    std::filesystem::path openedPath;

    auto open = [&](const std::filesystem::path& p) {
        if (p.empty()) return;
        out.open(p, std::ios::app | std::ios::binary);
        openedPath = p;
    };

    open(pathForToday());

    std::deque<Entry> local;
    while (true)
    {
        {
            std::unique_lock lk(mutex_);
            cv_.wait(lk, [&] { return !queue_.empty() || !running_.load(); });
            if (queue_.empty() && !running_.load()) break;
            local.swap(queue_);
        }

        // Roll over to next-day file if date changed.
        auto today = pathForToday();
        if (today != openedPath)
        {
            out.close();
            open(today);
        }

        for (auto& e : local)
        {
            char head[96];
            const std::string ts = formatTimestamp(e.qpc);
            const int n = std::snprintf(head, sizeof(head),
                "[%s] [%s] [t%llu] ", ts.c_str(), levelTag(e.level),
                static_cast<unsigned long long>(e.threadId));
            if (out.is_open())
            {
                out.write(head, n);
                out.write(e.text.data(), static_cast<std::streamsize>(e.text.size()));
                out.put('\n');
            }
        }
        if (out.is_open()) out.flush();
        local.clear();
    }
    if (out.is_open()) out.close();
}

} // namespace steiger
