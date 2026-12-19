#pragma once

namespace eacp::Graphics::detail
{
// Set by a cursor warp; the next mouse event clears it and drops its delta.
extern bool cursorWasWarped;
} // namespace eacp::Graphics::detail
