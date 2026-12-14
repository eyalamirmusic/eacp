#import <AppKit/AppKit.h>

#include "ClipboardImage.h"

namespace eacp::Clipboard
{
namespace
{
// PNG first: lossless and with alpha, where TIFF is what NSImage writes and
// JPEG what a browser's "Copy Image" sometimes leaves.
NSArray<NSPasteboardType>* readableImageTypes()
{
    return @[NSPasteboardTypePNG, NSPasteboardTypeTIFF, @"public.jpeg"];
}

NSData* encodePng(const Graphics::Image& image)
{
    if (!image.isValid() || image.isEmpty())
        return nil;

    try
    {
        const auto bytes = image.toPng();
        return [NSData dataWithBytes:bytes.data() length:bytes.getSize()];
    }
    catch (const std::exception&)
    {
        return nil;
    }
}
} // namespace

bool copyImage(const Graphics::Image& image)
{
    auto* png = encodePng(image);

    if (png == nil)
        return false;

    auto* pasteboard = [NSPasteboard generalPasteboard];
    [pasteboard clearContents];

    return [pasteboard setData:png forType:NSPasteboardTypePNG];
}

Graphics::Image getImage()
{
    auto* pasteboard = [NSPasteboard generalPasteboard];
    auto* type = [pasteboard availableTypeFromArray:readableImageTypes()];

    if (type == nil)
        return {};

    auto* data = [pasteboard dataForType:type];

    if (data == nil || data.length == 0)
        return {};

    return Graphics::Image::decode(static_cast<const std::uint8_t*>(data.bytes),
                                   static_cast<int>(data.length));
}

bool hasImage()
{
    auto* pasteboard = [NSPasteboard generalPasteboard];
    return [pasteboard availableTypeFromArray:readableImageTypes()] != nil;
}
} // namespace eacp::Clipboard
