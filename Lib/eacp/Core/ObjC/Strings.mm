#include "Strings.h"

namespace eacp::Strings
{
NSData* toNSData(std::string_view input)
{
    return [NSData dataWithBytes:input.data() length:input.size()];
}

NSString* toNSString(std::string_view input)
{
    auto string = toCFString(input);
    return [[(__bridge NSString*) string.get() retain] autorelease];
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
} // namespace eacp::Strings
