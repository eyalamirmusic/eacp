#pragma once

#include "Format.h"
#include "Pimpl.h"
#include "Strings.h"

#include <atomic>
#include <string>
#include <string_view>

namespace eacp
{

// Writes a timestamped line to stdout (and, on Windows, to OutputDebugString
// so it shows up in the debugger when stdout isn't captured). If setLogFile()
// is active, the line is also appended there, flushed per write. Safe to call
// from any thread. This is the sink; prefer LOG() below, which stringifies its
// arguments first.
void logMessage(std::string_view text);

// Logs any mix of strings, numbers and bools — e.g. LOG("status ", code, "/",
// total) — converting each argument via Strings::toString. Callers no longer
// need std::to_string (or manual concatenation) at the call site.
template <typename... Args>
void LOG(const Args&... args)
{
    logMessage(Strings::concat(args...));
}

// Logs a brace pattern - e.g. LOGF("hr = 0x{:08X}", code) - through
// Strings::format, for the lines LOG's plain concatenation cannot spell:
// widths, precision, hex.
template <typename... Args>
void LOGF(std::string_view pattern, const Args&... args)
{
    logMessage(Strings::format(pattern, args...));
}

// Routes future LOG() calls to also append to `path` (directory created on
// demand). Pass an empty string to stop file logging. Useful when stdout
// isn't reachable (CI, GUI-only sessions).
void setLogFile(std::string_view path);

// The path setLogFile stored; empty when none.
std::string getLogFile();

namespace Logging
{
// A flag one caller claims: claim() is true exactly once over the flag's life,
// whichever threads race for it. Constant-initialised, so a function-local
// `static constinit OnceFlag` costs no guard. LOG_ONCE is the usual way in.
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

// The same per key: claim(key) is true the first time that key is claimed,
// from any thread, and false after. For a line logged once per distinct value.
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

// LOG(...) the first time this call site is reached, from any thread, and
// never again in the process. The arguments are evaluated only then. Each
// expansion is its own site, so a template has one per specialisation.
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
