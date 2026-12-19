#pragma once

#include <eacp/Core/Utils/Common.h>

namespace eacp::Threads::Detail
{
bool isAppLaunching();
void callWhenAppFinishedLaunching(const Callback& func);

// Call after every runModal: re-issues this copy's quit if a modal used it up.
void resumeQuitAfterModal();

// Whether this copy's root loop has been asked to quit and has not yet ended.
bool isRootQuitPending();
} // namespace eacp::Threads::Detail
