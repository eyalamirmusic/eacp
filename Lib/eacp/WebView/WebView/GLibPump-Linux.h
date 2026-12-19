#pragma once

namespace eacp::Graphics::detail
{
// Pumps GLib's default main context from eacp's loop. Main thread only;
// installed once, never removed. False if another thread owns the context.
bool ensureGLibPump();
} // namespace eacp::Graphics::detail
