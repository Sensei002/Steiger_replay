// ---------------------------------------------------------------------------
// ILogger — minimal, thread-safe sink interface.
//
// The implementation (Phase 7) will append to %LOCALAPPDATA%\STEiGER Replay\
// logs\steiger.log with an in-process ring buffer that flushes from a low-
// priority worker, so the capture/encode hot paths never touch disk.
//
// Logging from the hot path uses LOG_TRACE / LOG_DEBUG which compile to
// no-ops in Release.
// ---------------------------------------------------------------------------

#pragma once

#include <string_view>

namespace steiger
{

enum class LogLevel : unsigned char
{
    Trace = 0,
    Debug,
    Info,
    Warn,
    Error,
    Fatal,
};

class ILogger
{
public:
    virtual ~ILogger() = default;

    // Logs a pre-formatted message. Implementations must be thread-safe
    // and lock-free on the hot path (use an SPSC ring + worker flush).
    virtual void log(LogLevel level, std::string_view msg) noexcept = 0;

    virtual void setLevel(LogLevel level) noexcept = 0;
    [[nodiscard]] virtual LogLevel level() const noexcept = 0;
};

} // namespace steiger
