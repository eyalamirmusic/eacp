#include "Common.h"

#include <eacp/Core/Apple/CFRef.h>

#include <CoreText/CoreText.h>

using namespace nano;
using namespace eacp;

namespace RealtimeTests
{
CFRef<CFAttributedStringRef> makeStyledText()
{
    auto font = CFRef {CTFontCreateWithName(CFSTR("Helvetica"), 12.0, nullptr)};

    const void* keys[] = {kCTFontAttributeName};
    const void* values[] = {font.get()};
    auto attributes = CFRef {CFDictionaryCreate(kCFAllocatorDefault,
                                                keys,
                                                values,
                                                1,
                                                &kCFTypeDictionaryKeyCallBacks,
                                                &kCFTypeDictionaryValueCallBacks)};

    return CFAttributedStringCreate(
        kCFAllocatorDefault, CFSTR("realtime"), attributes);
}

auto tFrameworksOperatorNewIsNotOwn =
    test("Realtime/frameworksOperatorNewIsNotOwn") = []
{
    auto text = makeStyledText();
    auto violations = Violations {};

    {
        auto probe = AllocationProbe {violations};
        auto line = CFRef {CTLineCreateWithAttributedString(text)};
    }

    check(violations.count > 0);
    check(violations.ownCount == 0);
};
} // namespace RealtimeTests
