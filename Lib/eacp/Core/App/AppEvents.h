#pragma once

#include "../Utils/Common.h"

namespace eacp::Apps
{
// macOS only: the Dock icon clicked while no window is visible.
void setReopenHandler(const Callback& handler);
const Callback& getReopenHandler();

// iOS and Android only; called on the main thread.
void setSuspendHandler(std::function<void(bool suspended)> handler);

namespace Detail
{
void setSuspended(bool suspended);
} // namespace Detail

// macOS only. Return false to refuse a user's quit request; quit() and a
// system logout bypass it.
void setQuitHandler(std::function<bool()> handler);

// On Windows, a build that is not distribution signed quits when the process that
// started it exits. Pass false to keep running; call before run<T>() or from the
// app struct's constructor. No effect elsewhere.
void setQuitsWithParent(bool quits);
bool quitsWithParent();

// A replacement NSApplicationDelegate calls this from
// applicationShouldTerminate: and replies NSTerminateCancel.
void requestQuit();

// Always false off macOS.
bool isSystemPoweringOff();

namespace Detail
{
void observeSystemPowerOff();
} // namespace Detail
} // namespace eacp::Apps
