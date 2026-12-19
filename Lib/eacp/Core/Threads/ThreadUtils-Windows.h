#pragma once

#include "../Utils/WinInclude.h"

#include "ThreadUtils.h"

namespace eacp::Threads
{

void initMainThread();

// Re-seeds the main-thread identity to the calling thread.
void setCurrentThreadAsMainFallback();

// Clears SEM_NOGPFAULTERRORBOX, and keeps initMainThread from setting it, so
// the crash reporter sees fast-fail and heap-corruption crashes.
void keepWindowsErrorReportingOn();

void shutdownMainThread();

// Kills every thread timer still registered; their Timers stay safe to destroy.
void stopLiveTimers();

} // namespace eacp::Threads
