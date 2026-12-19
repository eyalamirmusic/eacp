#pragma once

#include "Format.h"
#include "Pimpl.h"
#include "Strings.h"

#include <atomic>
#include <string>
#include <string_view>

namespace eacp
{

// A timestamped line to stdout, the debugger on Windows and any setLogFile.
// Any thread.
void logMessage(std::string_view text);

// LOG("status ", code, "/", total): each argument through Strings::toString.
template <typename... Args>
void LOG(const Args&... args)
{
    logMessage(Strings::concat(args...));
}

// LOGF("hr = 0x{:08X}", code): a pattern through Strings::format.
template <typename... Args>
void LOGF(std::string_view pattern, const Args&... args)
{
    logMessage(Strings::format(pattern, args...));
}

// Also appends every later line to path, flushed per write; empty stops it.
void setLogFile(std::string_view path);

// The path setLogFile stored; empty when none.
std::string getLogFile();

namespace Logging
{
// claim() is true exactly once over the flag's life, from any thread.
class OnceFlag
{
public:
    constexpr OnceFlag() = default;

    OnceFlag(const OnceFlag&) = delete;
    OnceFlag& operator=(const OnceFlag&) = delete;

    bool claim() noexcept
    {
        return !claimed.exchange(true, std::memory_order_relaxed);
    }

private:
    std::atomic<bool> claimed {false};
};

// claim(key) is true the first time that key is claimed, from any thread.
class OnceSet
{
public:
    OnceSet();

    OnceSet(const OnceSet&) = delete;
    OnceSet& operator=(const OnceSet&) = delete;

    bool claim(std::string_view key);

private:
    struct Keys;
    Pimpl<Keys> keys;
};
} // namespace Logging

} // namespace eacp

// LOG(...) once per call site per process; the arguments are evaluated only
// then. A template has one site per specialisation.
#define LOG_ONCE(...)                                                               \
    do                                                                              \
    {                                                                               \
        static constinit auto eacpLogOnceFlag = ::eacp::Logging::OnceFlag {};       \
        if (eacpLogOnceFlag.claim())                                                \
            ::eacp::LOG(__VA_ARGS__);                                               \
    } while (false)

// LOGF(...) under the same rule.
#define LOGF_ONCE(...)                                                              \
    do                                                                              \
    {                                                                               \
        static constinit auto eacpLogOnceFlag = ::eacp::Logging::OnceFlag {};       \
        if (eacpLogOnceFlag.claim())                                                \
            ::eacp::LOGF(__VA_ARGS__);                                              \
    } while (false)
