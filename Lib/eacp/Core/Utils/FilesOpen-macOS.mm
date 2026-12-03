#import <AppKit/AppKit.h>

#include "FilesPlatform.h"

#include "../ObjC/Strings.h"

namespace eacp::Detail
{
namespace
{
// Launch Services opens a directory in Finder, a file (or an .app bundle)
// with its default application and a web URL in the default browser;
// openURL: answers once the request is handed off, without waiting for the
// application it starts.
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

// An empty root path asks Finder for a new window on the item's own folder,
// with the item selected.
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
