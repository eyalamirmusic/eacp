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
    return [UIPasteboard generalPasteboard].hasStrings == YES;
}

bool copyFiles(const Vector<std::string>&)
{
    return false;
}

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
    return [[UIPasteboard generalPasteboard]
        containsPasteboardTypes:@[@"public.file-url"]];
}
} // namespace eacp::Clipboard
