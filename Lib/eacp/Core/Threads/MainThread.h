#pragma once

namespace eacp::Threads::Detail
{
void setCurrentThreadAsMain();

// The platform's own answer, asked only while no main thread is known.
bool isDefaultMainThread();
} // namespace eacp::Threads::Detail
