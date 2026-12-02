#include "EventLoop.h"
#include "CallAfter.h"
#include "../App/Shutdown.h"

namespace eacp::Threads
{

// CFRunLoop semantics: quit() only affects the innermost pump (CFRunLoopStop
// is reference-counted), so stopEventLoop and EventLoop::quit share an
// implementation. Windows needs a split — stopEventLoop must only unblock the
// innermost runFor without terminating the outer run() — and provides its own
// override in EventLoop-Windows.cpp, as Linux does in EventLoop-Linux.cpp.
void stopEventLoop()
{
    getEventLoop().quit();
}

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
