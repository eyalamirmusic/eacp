#include "Common.h"

#include <eacp/Core/App/ScreenAwake.h>

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/pwr_mgt/IOPMLib.h>
#include <unistd.h>

#include <optional>

// The IOKit assertion itself, read back from the power manager: present while
// a holder lives, gone once the last one does.

using namespace nano;
using namespace eacp;

namespace ScreenAwakeMacTests
{
int displaySleepAssertionsHeldByThisProcess()
{
    auto byProcess = CFDictionaryRef {};

    if (IOPMCopyAssertionsByProcess(&byProcess) != kIOReturnSuccess
        || byProcess == nullptr)
        return -1;

    auto pid = (int) getpid();
    auto* key = CFNumberCreate(nullptr, kCFNumberIntType, &pid);
    auto* assertions = (CFArrayRef) CFDictionaryGetValue(byProcess, key);
    CFRelease(key);

    auto count = 0;
    auto total = assertions != nullptr ? CFArrayGetCount(assertions) : 0;

    for (auto index = CFIndex {0}; index < total; ++index)
    {
        auto* assertion =
            (CFDictionaryRef) CFArrayGetValueAtIndex(assertions, index);
        auto* type =
            (CFStringRef) CFDictionaryGetValue(assertion, kIOPMAssertionTypeKey);

        if (type != nullptr
            && CFStringCompare(
                   type, kIOPMAssertionTypePreventUserIdleDisplaySleep, 0)
                   == kCFCompareEqualTo)
            ++count;
    }

    CFRelease(byProcess);
    return count;
}

auto tAssertionFollowsHolders =
    test("ScreenAwake/macOSAssertionFollowsTheHolders") = []
{
    check(Apps::canKeepScreenAwake());
    check(displaySleepAssertionsHeldByThisProcess() == 0);

    {
        auto first = Apps::KeepScreenAwake {};
        auto second = Apps::KeepScreenAwake {};
        check(Threads::flushMessageThread());
        check(displaySleepAssertionsHeldByThisProcess() == 1);
    }

    check(Threads::flushMessageThread());
    check(displaySleepAssertionsHeldByThisProcess() == 0);
};
} // namespace ScreenAwakeMacTests
