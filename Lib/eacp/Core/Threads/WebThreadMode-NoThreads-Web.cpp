#include "WebThreadMode-Web.h"
#include "../Platform/Platform.h"

// The one-thread answers, weak so that eacp-web-threads replaces them in the
// executables that link it.
namespace eacp
{
__attribute__((weak)) bool Platform::webHasThreads()
{
    return false;
}

__attribute__((weak)) bool Threads::WebThreadMode::isMainThread()
{
    return true;
}

__attribute__((weak)) void Threads::WebThreadMode::runOnMainThread(Callback func)
{
    func();
}

__attribute__((weak)) void Threads::WebThreadMode::holdRootLoopOpen() {}
} // namespace eacp
