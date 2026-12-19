#import <AppKit/AppKit.h>

#include "Haptics.h"

namespace eacp::Haptics
{
static NSHapticFeedbackPattern nativePattern(Detail::MacPattern pattern)
{
    switch (pattern)
    {
        case Detail::MacPattern::alignment:
            return NSHapticFeedbackPatternAlignment;
        case Detail::MacPattern::levelChange:
            return NSHapticFeedbackPatternLevelChange;
        case Detail::MacPattern::generic:
            break;
    }

    return NSHapticFeedbackPatternGeneric;
}

bool Detail::nativeIsAvailable()
{
    return true;
}

void Detail::playNative(const Feedback& feedback)
{
    auto pattern = nativePattern(macPatternFor(feedback));
    [[NSHapticFeedbackManager defaultPerformer]
        performFeedbackPattern:pattern
               performanceTime:NSHapticFeedbackPerformanceTimeNow];
}

void Detail::prepareNative() {}
} // namespace eacp::Haptics
