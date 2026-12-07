#include "Common.h"

#include <eacp/Core/Apple/CFStrings.h>

namespace CFStringsTests
{
using namespace nano;

eacp::CFRef<CFStringRef> fromUtf16(std::u16string_view units)
{
    auto* data = reinterpret_cast<const UniChar*>(units.data());
    auto size = static_cast<CFIndex>(units.size());

    return {CFStringCreateWithCharacters(kCFAllocatorDefault, data, size)};
}

auto tNullIsEmpty = test("CFStrings/toStdString of null is empty") = []
{ check(eacp::Strings::toStdString(static_cast<CFStringRef>(nullptr)).empty()); };

auto tKeepsEmbeddedNul = test("CFStrings/toStdString keeps an embedded NUL") = []
{
    auto string = fromUtf16(std::u16string_view {u"a\0b", 3});

    check(CFStringGetLength(string) == 3);
    check(eacp::Strings::toStdString(string) == std::string_view {"a\0b", 3});
};

auto tWholeStringConverted =
    test("CFStrings/toStdString converts every character of a long string") = []
{
    // Three bytes of UTF-8 per UTF-16 unit, so a buffer sized by units truncates.
    auto text = std::u16string(5000, u'€');
    auto expected = std::string {};

    for (auto i = 0; i < 5000; ++i)
        expected += "\xE2\x82\xAC";

    check(eacp::Strings::toStdString(fromUtf16(text)) == expected);
};

auto tSurrogatePair = test("CFStrings/toStdString joins a surrogate pair") = []
{
    auto string = fromUtf16(u"x\U0001F600");
    check(eacp::Strings::toStdString(string) == "x\xF0\x9F\x98\x80");
};

auto tLoneSurrogate =
    test("CFStrings/toStdString replaces an unpaired surrogate") = []
{
    const char16_t units[] = {u'x', 0xD800, u'y'};
    auto string = fromUtf16(std::u16string_view {units, 3});

    check(eacp::Strings::toStdString(string)
          == "x\xEF\xBF\xBD"
             "y");
};

auto tRoundTrip = test("CFStrings/toCFString and toStdString round-trip") = []
{
    for (auto text: {std::string_view {""},
                     std::string_view {"a\0b", 3},
                     std::string_view {"caf\xC3\xA9 \xF0\x9F\x98\x80"}})
    {
        auto string = eacp::Strings::toCFString(text);

        check(string.get() != nullptr);
        check(eacp::Strings::toStdString(string) == text);
    }
};

auto tInvalidUtf8 = test("CFStrings/toCFString replaces invalid UTF-8") = []
{
    auto string = eacp::Strings::toCFString("a\xFF"
                                            "b");

    check(string.get() != nullptr);
    check(eacp::Strings::toStdString(string)
          == "a\xEF\xBF\xBD"
             "b");
};

auto tRefReleases = test("CFStrings/CFRef releases once and moves ownership") = []
{
    // An array, since a short string can be a tagged pointer with no count.
    auto* raw = CFArrayCreateMutable(kCFAllocatorDefault, 0, nullptr);
    CFRetain(raw);

    {
        auto first = eacp::CFRef<CFMutableArrayRef> {raw};
        auto second = std::move(first);

        check(!first);
        check(second.get() == raw);
        check(CFGetRetainCount(raw) == 2);
    }

    check(CFGetRetainCount(raw) == 1);
    CFRelease(raw);
};
} // namespace CFStringsTests
