#include "Strings.h"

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

CFStringRef createCFStringNeverNull(std::string_view utf8)
{
    auto* string = createCFString(utf8);

    if (string == nullptr)
        string = createCFString(sanitizeUtf8(utf8));

    if (string == nullptr)
        string = static_cast<CFStringRef>(CFRetain(CFSTR("")));

    return string;
}
} // namespace

NSData* toNSData(std::string_view input)
{
    return [NSData dataWithBytes:input.data() length:input.size()];
}

CFRef<CFStringRef> toCFString(std::string_view input)
{
    return {createCFStringNeverNull(input)};
}

NSString* toNSString(std::string_view input)
{
    return [(__bridge NSString*) createCFStringNeverNull(input) autorelease];
}

std::string toStdString(NSError* error)
{
    if (error == nil)
        return {};

    return toStdString(error.localizedDescription);
}

std::string toStdString(NSData* data)
{
    if (data == nil || data.length == 0)
        return {};

    return {(const char*) data.bytes, data.length};
}

std::string toStdString(NSString* string)
{
    return toStdString((__bridge CFStringRef) string);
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
