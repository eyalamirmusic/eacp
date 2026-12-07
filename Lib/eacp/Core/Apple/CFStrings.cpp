#include "CFStrings.h"

#include <eacp/Core/Utils/Strings.h>

namespace eacp::Strings
{
namespace
{
CFStringRef createCFString(std::string_view utf8)
{
    return CFStringCreateWithBytes(kCFAllocatorDefault,
                                   reinterpret_cast<const UInt8*>(utf8.data()),
                                   static_cast<CFIndex>(utf8.size()),
                                   kCFStringEncodingUTF8,
                                   false);
}
} // namespace

CFRef<CFStringRef> toCFString(std::string_view input)
{
    auto* string = createCFString(input);

    if (string == nullptr)
        string = createCFString(sanitizeUtf8(input));

    if (string == nullptr)
        string = static_cast<CFStringRef>(CFRetain(CFSTR("")));

    return {string};
}

std::string toStdString(CFStringRef string)
{
    if (string == nullptr)
        return {};

    const auto length = CFStringGetLength(string);
    auto units = std::u16string(static_cast<std::size_t>(length), u'\0');
    CFStringGetCharacters(
        string, CFRangeMake(0, length), reinterpret_cast<UniChar*>(units.data()));

    return toUtf8(units);
}
} // namespace eacp::Strings
