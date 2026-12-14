#include "FilePicker-Apple.h"

#include "../ObjC/Strings.h"

namespace eacp::Apps::Detail
{
NSArray<UTType*>* contentTypesFor(const Vector<std::string>& extensions)
{
    auto* types = [NSMutableOrderedSet<UTType*> orderedSet];

    for (const auto& extension: extensions)
    {
        auto* type =
            [UTType typeWithFilenameExtension:Strings::toNSString(extension)];

        if (type != nil)
            [types addObject:type];
    }

    return types.array;
}

NSArray<UTType*>* documentTypesFor(const Vector<std::string>& extensions)
{
    auto* types = contentTypesFor(extensions);

    if (types.count == 0)
        return @[UTTypeItem];

    return types;
}

Vector<std::string> pathsFrom(NSArray<NSURL*>* urls)
{
    auto paths = Vector<std::string> {};

    for (NSURL* url in urls)
    {
        if (url.isFileURL && url.fileSystemRepresentation != nullptr)
            paths.add(std::string(url.fileSystemRepresentation));
    }

    return paths;
}
} // namespace eacp::Apps::Detail
