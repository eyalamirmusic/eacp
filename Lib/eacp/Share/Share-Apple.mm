#include "Share-Apple.h"

#include <eacp/Core/ObjC/Strings.h>

namespace eacp::Share::Detail
{
NSArray* shareItemsFor(const ShareOptions& options)
{
    auto* items = [NSMutableArray array];

    for (auto& file: options.files)
        [items addObject:[NSURL fileURLWithPath:Strings::toNSString(file.str())]];

    if (!options.text.empty())
        [items addObject:Strings::toNSString(options.text)];

    if (!options.url.empty())
    {
        if (auto* url = [NSURL URLWithString:Strings::toNSString(options.url)])
            [items addObject:url];
        else
            [items addObject:Strings::toNSString(options.url)];
    }

    return items;
}
} // namespace eacp::Share::Detail
