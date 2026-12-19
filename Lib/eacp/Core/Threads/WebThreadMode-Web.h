#pragma once

#include "../Utils/Common.h"

// Weak one-thread answers in eacp-core; eacp-web-threads replaces them.
namespace eacp::Threads::WebThreadMode
{
bool isMainThread();

// Off the main thread only; func runs on a later turn of the main loop.
void runOnMainThread(Callback func);

// Call as the root loop hands the main thread back to the host.
void holdRootLoopOpen();
} // namespace eacp::Threads::WebThreadMode
