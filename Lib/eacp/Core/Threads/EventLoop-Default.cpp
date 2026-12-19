#include "EventLoop.h"
#include "CallAfter.h"
#include "../App/Shutdown.h"

namespace eacp::Threads
{

void attachCurrentThreadAsMain() {}

void detachCurrentThreadAsMain()
{
    Apps::Detail::runShutdownCallbacks();
    stopCallAfterScheduler();
}

} // namespace eacp::Threads
