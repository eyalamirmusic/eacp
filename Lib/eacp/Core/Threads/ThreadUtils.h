#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace eacp::Threads
{
void assertMainThread();
bool isMainThread();

std::uint64_t currentThreadId();

// Logical cores, 0 when the platform cannot tell.
int hardwareConcurrency();

void yieldCurrentThread();

// The CPU's hint for the body of a spin loop; never a system call.
void spinPause() noexcept;

enum class ThreadPriority
{
    Low,
    Normal,
    High
};

// Cut to the platform's limit by fitThreadName.
void setCurrentThreadName(std::string_view name);

// Desktop Linux has no levels, only drops an inherited realtime policy. On
// Android raising the priority may be refused.
void setCurrentThreadPriority(ThreadPriority priority);

// `name` cut to `maxLength` bytes, shortening the text before a trailing
// number rather than the number, so "EACP Pool Thread 12" keeps its "12".
std::string fitThreadName(std::string_view name, int maxLength);

// Milliseconds, fractional; 0 leaves a figure unset.
struct RealtimeOptions
{
    double periodMs = 0.0;
    double processingTimeMs = 0.0;
    double maxProcessingTimeMs = 0.0;

    // One buffer's duration as the deadline.
    static RealtimeOptions forAudio(int framesPerBuffer, double sampleRate);
};

// For the calling thread. Returns whether it took; when it did not, the thread
// is left High. Nothing on Android.
bool setCurrentThreadRealtime(const RealtimeOptions& options);

// Undoes setCurrentThreadRealtime on the calling thread.
void endCurrentThreadRealtime();

} // namespace eacp::Threads
