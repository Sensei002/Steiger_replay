// ---------------------------------------------------------------------------
// ThreadName — utility for naming worker threads in the debugger / ETW.
//
// Naming threads makes profiling traces ("Capture", "Encoder", "BufferGc")
// readable. SetThreadDescription is available on Windows 10 1607+.
// ---------------------------------------------------------------------------

#pragma once

#include <Windows.h>
#include <string_view>

namespace steiger::win
{

inline void setCurrentThreadName(std::wstring_view name) noexcept
{
    ::SetThreadDescription(::GetCurrentThread(), name.data());
}

} // namespace steiger::win
