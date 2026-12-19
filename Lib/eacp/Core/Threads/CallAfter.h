#pragma once

namespace eacp::Threads
{
// Internal to eacp: joins callAfter's thread and drops its pending callbacks.
void stopCallAfterScheduler();
} // namespace eacp::Threads
