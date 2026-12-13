#include "ThreadUtils.h"
#include "WebThreadMode-Web.h"

#include <cassert>

namespace eacp::Threads
{
bool isMainThread()
{
    return WebThreadMode::isMainThread();
}

void assertMainThread()
{
    assert(isMainThread());
}

void setCurrentThreadName(std::string_view) {}

void setCurrentThreadPriority(ThreadPriority) {}

bool setCurrentThreadRealtime(const RealtimeOptions&)
{
    return false;
}

void endCurrentThreadRealtime() {}
} // namespace eacp::Threads
