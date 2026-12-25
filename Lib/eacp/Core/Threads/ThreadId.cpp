#include "MainThread.h"
#include "ThreadUtils.h"
#include "../Utils/Strings.h"

#include <atomic>
#include <cassert>
#include <functional>
#include <thread>

#if defined(_MSC_VER)
#include <intrin.h>
#endif

namespace eacp::Threads
{
namespace
{
std::atomic<std::thread::id> knownMainThread;
static_assert(std::atomic<std::thread::id>::is_always_lock_free);

void setCurrentThreadAsMainIfNoneKnown()
{
    auto noThread = std::thread::id {};
    knownMainThread.compare_exchange_strong(
        noThread, std::this_thread::get_id(), std::memory_order_relaxed);
}

bool checkDefaultMainThread()
{
    if (!Detail::isDefaultMainThread())
        return false;

    setCurrentThreadAsMainIfNoneKnown();
    return true;
}

std::size_t threadNameNumberStart(std::string_view name)
{
    auto lastNonDigit = name.find_last_not_of("0123456789");
    auto start = lastNonDigit == std::string_view::npos ? 0 : lastNonDigit + 1;

    if (start == name.size())
        return start;

    if (start > 0 && name[start - 1] == ' ')
        --start;

    return start;
}
} // namespace

void Detail::setCurrentThreadAsMain()
{
    knownMainThread.store(std::this_thread::get_id(), std::memory_order_relaxed);
}

bool isMainThread()
{
    auto mainThread = knownMainThread.load(std::memory_order_relaxed);

    if (mainThread == std::thread::id {})
        return checkDefaultMainThread();

    return std::this_thread::get_id() == mainThread;
}

void assertMainThread()
{
    assert(isMainThread() && "Must be accessed from Main Thread");
}

std::uint64_t currentThreadId()
{
    return static_cast<std::uint64_t>(
        std::hash<std::thread::id> {}(std::this_thread::get_id()));
}

int hardwareConcurrency()
{
    return static_cast<int>(std::thread::hardware_concurrency());
}

void yieldCurrentThread()
{
    std::this_thread::yield();
}

void spinPause() noexcept
{
#if defined(_MSC_VER) && (defined(_M_ARM64) || defined(_M_ARM64EC))
    __yield();
#elif defined(_MSC_VER)
    _mm_pause();
#elif defined(__x86_64__) || defined(__i386__)
    __builtin_ia32_pause();
#elif defined(__aarch64__) || defined(__arm__)
    __asm__ __volatile__("yield");
#endif
}

RealtimeOptions RealtimeOptions::forAudio(int framesPerBuffer, double sampleRate)
{
    if (framesPerBuffer <= 0 || sampleRate <= 0.0)
        return {};

    auto options = RealtimeOptions {};
    options.maxProcessingTimeMs = framesPerBuffer / sampleRate * 1000.0;
    return options;
}

std::string fitThreadName(std::string_view name, int maxLength)
{
    if (maxLength <= 0)
        return {};

    auto limit = static_cast<std::size_t>(maxLength);

    if (name.size() <= limit)
        return std::string {name};

    auto suffix = name.substr(threadNameNumberStart(name));

    if (suffix.size() >= limit)
        return std::string {name.substr(name.size() - limit)};

    auto base = Strings::truncateUtf8(name, limit - suffix.size());
    return std::string {base} + std::string {suffix};
}
} // namespace eacp::Threads
