#pragma once

#include <chrono>
#include <optional>

#ifndef _WIN32
#include <time.h>
#endif

namespace eacp::Testing
{
// The time the calling thread has spent running on a core; empty on Windows.
inline std::optional<std::chrono::nanoseconds> threadCpuTime()
{
#ifndef _WIN32
    auto time = timespec {};

    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &time) == 0)
        return std::chrono::seconds {time.tv_sec}
               + std::chrono::nanoseconds {time.tv_nsec};
#endif

    return std::nullopt;
}
} // namespace eacp::Testing
