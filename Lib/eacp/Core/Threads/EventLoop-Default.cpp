#include "EventLoop.h"
#include "CallAfter.h"
#include "../App/Shutdown.h"

namespace eacp::Threads
{

// The main run loop is a process singleton here (CFRunLoopGetMain), so a
// hosted eacp copy's callAsync and timers already reach the host's loop
// without any setup.
void attachCurrentThreadAsMain() {}

// The shutdown callbacks (app-scoped objects, the shared pool's threads, the
// launched ones) and the scheduler are this copy's own here, and a host that
// unloads the image cannot be left with them running. The scheduler goes after
// the threads, so none of them can start it again.
void detachCurrentThreadAsMain()
{
    Apps::Detail::runShutdownCallbacks();
    stopCallAfterScheduler();
}

} // namespace eacp::Threads
