#import <UIKit/UIKit.h>

#include "Clipboard.h"

#include "../ObjC/Strings.h"

namespace eacp::Clipboard
{
bool copyText(std::string_view text)
{
    auto storage = std::string {text};
    [UIPasteboard generalPasteboard].string = Strings::toNSString(storage);
    return true;
}

std::string getText()
{
    auto* text = [UIPasteboard generalPasteboard].string;

    if (text == nil)
        return {};

    return Strings::toStdString(text);
}

bool hasText()
{
    // UIPasteboard answers this without materialising the string, which on iOS
    // also avoids the paste-notification banner a read would trigger.
    return [UIPasteboard generalPasteboard].hasStrings == YES;
}

bool copyFiles(const Vector<std::string>&)
{
    return false;
}

// Another app's file URL names a path inside its own sandbox, which this one
// cannot open, so only the URLs an app of ours or the Files app put there are
// of any use; they are still returned as found and left to the caller to open.
Vector<std::string> getFiles()
{
    auto paths = Vector<std::string> {};

    for (NSURL* url in [UIPasteboard generalPasteboard].URLs)
        if (url.isFileURL && url.path != nil)
            paths.add(Strings::toStdString(url.path));

    return paths;
}

bool hasFiles()
{
    // A type check, like hasStrings, so asking shows no paste banner.
    return [[UIPasteboard generalPasteboard]
        containsPasteboardTypes:@[@"public.file-url"]];
}
} // namespace eacp::Clipboard
