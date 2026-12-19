#import <AppKit/AppKit.h>

#include "FilesPlatform.h"

#include "../ObjC/Strings.h"

namespace eacp::Detail
{
namespace
{
bool openWithWorkspace(NSURL* url)
{
    if (url == nil)
        return false;

    return [[NSWorkspace sharedWorkspace] openURL:url];
}
} // namespace

bool openWithSystem(const FilePath& target)
{
    @autoreleasepool
    {
        auto* path = Strings::toNSString(target.str());

        if (path == nil)
            return false;

        return openWithWorkspace([NSURL fileURLWithPath:path]);
    }
}

bool openUrlWithSystem(const std::string& url)
{
    if (url.empty())
        return false;

    @autoreleasepool
    {
        auto* text = Strings::toNSString(url);

        if (text == nil)
            return false;

        return openWithWorkspace([NSURL URLWithString:text]);
    }
}

bool revealInFileManager(const FilePath& target)
{
    @autoreleasepool
    {
        auto* path = Strings::toNSString(target.str());

        if (path == nil)
            return false;

        return [[NSWorkspace sharedWorkspace] selectFile:path
                                inFileViewerRootedAtPath:@""];
    }
}
} // namespace eacp::Detail
