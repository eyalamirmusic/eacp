#pragma once

#include "../Utils/Common.h"

// What a web executable's thread mode decides, picked at link time like the
// nested pump: eacp-core defines the one-thread answers weakly
// (WebThreadMode-NoThreads-Web.cpp), and an executable linking
// eacp-web-threads gets WebThreadMode-Threads-Web.cpp's in their place, with
// -pthread. eacp-core itself is compiled the same for both, with atomics.
namespace eacp::Threads::WebThreadMode
{
// Whether this thread is the main runtime thread, the one with the loop.
bool isMainThread();

// Hands func to the main runtime thread, which runs it on a later turn of its
// loop. Only asked off the main thread, so a one-thread link never needs it.
void runOnMainThread(Callback func);

// Called as the root loop hands the main thread back to the host. With
// threads a worker may still post to it, so node must not exit for want of
// anything pending on the main thread (its workers do not hold it open).
void holdRootLoopOpen();
} // namespace eacp::Threads::WebThreadMode
