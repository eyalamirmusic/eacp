#import <UIKit/UIKit.h>

#include "ClipboardImage.h"

namespace eacp::Clipboard
{
namespace
{
NSArray<NSString*>* encodedImageTypes()
{
    return @[@"public.png", @"public.jpeg", @"public.heic", @"public.tiff"];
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

// The bytes as another app left them, so a PNG's alpha survives; failing
// that, UIPasteboard's own UIImage, which it can make from any image type.
NSData* readImageData(UIPasteboard* pasteboard)
{
    for (NSString* type in encodedImageTypes())
        if (auto* data = [pasteboard dataForPasteboardType:type])
            return data;

    if (auto* image = pasteboard.image)
        return UIImagePNGRepresentation(image);

    return nil;
}
} // namespace

bool copyImage(const Graphics::Image& image)
{
    auto* png = encodePng(image);

    if (png == nil)
        return false;

    [[UIPasteboard generalPasteboard] setData:png forPasteboardType:@"public.png"];
    return true;
}

Graphics::Image getImage()
{
    auto* pasteboard = [UIPasteboard generalPasteboard];

    if (!pasteboard.hasImages)
        return {};

    auto* data = readImageData(pasteboard);

    if (data == nil || data.length == 0)
        return {};

    return Graphics::Image::decode(static_cast<const std::uint8_t*>(data.bytes),
                                   static_cast<int>(data.length));
}

bool hasImage()
{
    // Like hasStrings, answered without reading the item, so no paste banner.
    return [UIPasteboard generalPasteboard].hasImages == YES;
}
} // namespace eacp::Clipboard
