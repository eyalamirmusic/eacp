#include "ScreenAwake.h"

#include "../Utils/WinInclude.h"

namespace eacp::Apps::Detail
{
bool platformCanKeepScreenAwake()
{
    return true;
}

// Main thread only: the state belongs to the thread that set it.
void setPlatformScreenAwake(bool awake)
{
    auto flags = awake ? ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED
                       : ES_CONTINUOUS;
    SetThreadExecutionState(flags);
}
} // namespace eacp::Apps::Detail
