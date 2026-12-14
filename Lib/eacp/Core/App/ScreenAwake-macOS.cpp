#include "ScreenAwake.h"

#include <IOKit/pwr_mgt/IOPMLib.h>

namespace eacp::Apps::Detail
{
namespace
{
IOPMAssertionID& assertion()
{
    static auto id = IOPMAssertionID {kIOPMNullAssertionID};
    return id;
}
} // namespace

bool platformCanKeepScreenAwake()
{
    return true;
}

void setPlatformScreenAwake(bool awake)
{
    auto& id = assertion();

    if (id != kIOPMNullAssertionID)
    {
        IOPMAssertionRelease(id);
        id = kIOPMNullAssertionID;
    }

    if (awake)
        IOPMAssertionCreateWithName(kIOPMAssertionTypePreventUserIdleDisplaySleep,
                                    kIOPMAssertionLevelOn,
                                    CFSTR("Keeping the screen awake"),
                                    &id);
}
} // namespace eacp::Apps::Detail
