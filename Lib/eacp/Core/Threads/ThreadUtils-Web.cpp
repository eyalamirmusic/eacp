#include "ThreadUtils.h"
#include "MainThread.h"
#include "WebThreadMode-Web.h"

namespace eacp::Threads
{
bool Detail::isDefaultMainThread()
{
    return WebThreadMode::isMainThread();
}

void setCurrentThreadName(std::string_view) {}

void setCurrentThreadPriority(ThreadPriority) {}

bool setCurrentThreadRealtime(const RealtimeOptions&)
{
    return false;
}

void endCurrentThreadRealtime() {}
} // namespace eacp::Threads
