#pragma once

#include <functional>

namespace eacp::Graphics
{
// Main thread only, at a plug-in's module exit, after every window, view and
// GPU resource is gone. Windows only; see Docs/Architecture.md, "Windows devices".
void releaseSharedDevices();

// Run by releaseSharedDevices, last registered first. Never unregistered, so
// register only from storage that is never destroyed. Main thread only.
void addSharedDevicesReleaseListener(std::function<void()> listener);
} // namespace eacp::Graphics
