#include "Common.h"

#include <eacp/Core/ObjC/Strings.h>

using namespace nano;

auto tNSStringKeepsEmbeddedNul =
    test("Strings/toNSString keeps an embedded NUL") = []
{
    @autoreleasepool
    {
        auto* string = eacp::Strings::toNSString(std::string_view {"a\0b", 3});

        check(string != nil);
        check(string.length == 3);
        check(eacp::Strings::toStdString(string) == std::string_view {"a\0b", 3});
    }
};

auto tNSStringSanitizesInvalidUtf8 =
    test("Strings/toNSString replaces invalid UTF-8 rather than failing") = []
{
    @autoreleasepool
    {
        auto* string = eacp::Strings::toNSString("a\xFF"
                                                 "b");

        check(string != nil);
        check(eacp::Strings::toStdString(string)
              == "a\xEF\xBF\xBD"
                 "b");
        check(eacp::Strings::toNSString("").length == 0);
    }
};

auto tNSStringRoundTrip = test("Strings/toNSString and toStdString round-trip") = []
{
    @autoreleasepool
    {
        const auto text = std::string {"caf\xC3\xA9 \xF0\x9F\x98\x80"};
        check(eacp::Strings::toStdString(eacp::Strings::toNSString(text)) == text);
    }
};

auto tStdStringOfNilIsEmpty = test("Strings/toStdString of nil is empty") = []
{
    check(eacp::Strings::toStdString(static_cast<NSString*>(nil)).empty());
    check(eacp::Strings::toStdString(static_cast<NSError*>(nil)).empty());
    check(eacp::Strings::toStdString(static_cast<NSData*>(nil)).empty());
    check(eacp::Strings::toStdString(static_cast<CFStringRef>(nullptr)).empty());
};

auto tStdStringOfError = test("Strings/toStdString of an error is its description") =
    []
{
    @autoreleasepool
    {
        auto* info = @{NSLocalizedDescriptionKey: @"went wrong"};
        auto* error = [NSError errorWithDomain:@"eacp" code:1 userInfo:info];

        check(eacp::Strings::toStdString(error) == "went wrong");
    }
};

auto tStdStringReplacesLoneSurrogate =
    test("Strings/toStdString replaces an unpaired surrogate") = []
{
    @autoreleasepool
    {
        const unichar units[] = {u'x', 0xD800};
        auto* string = [NSString stringWithCharacters:units length:2];

        check(eacp::Strings::toStdString(string) == "x\xEF\xBF\xBD");
    }
};

auto tCFStringIsNeverNull = test("Strings/toCFString is never null") = []
{
    for (auto text: {std::string_view {""},
                     std::string_view {"\xC0\x80\xED\xA0\x80"},
                     std::string_view {"a\0b", 3},
                     std::string_view {"\xE2\x82\xAC"}})
    {
        auto string = eacp::Strings::toCFString(text);

        check(string.get() != nullptr);
        check(eacp::Strings::toStdString(string.get())
              == eacp::Strings::sanitizeUtf8(text));
    }
};
