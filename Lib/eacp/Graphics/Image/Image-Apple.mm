#import <CoreGraphics/CoreGraphics.h>
#import <ImageIO/ImageIO.h>
#include <algorithm>
#include <cstring>

#include "ImageCodec.h"
#include "ImageOps.h"

#include "../Primitives/GraphicUtils.h"

#include <eacp/Core/ObjC/CFRef.h>

namespace eacp::Graphics::detail
{
namespace
{
CFRef<CGColorSpaceRef> deviceRGB()
{
    return {CGColorSpaceCreateDeviceRGB()};
}

// False when the layout is not 8-bit straight RGBA or RGBX.
bool extractStraightRGBA(CGImageRef image, int width, int height, ImageData& out)
{
    if (CGImageGetBitsPerComponent(image) != 8
        || CGImageGetBitsPerPixel(image) != 32)
        return false;

    auto info = CGImageGetBitmapInfo(image);
    auto order = info & kCGBitmapByteOrderMask;
    if (order != kCGBitmapByteOrderDefault && order != kCGBitmapByteOrder32Big)
        return false;

    auto alpha = CGImageGetAlphaInfo(image);
    if (alpha != kCGImageAlphaLast && alpha != kCGImageAlphaNoneSkipLast)
        return false;

    auto* provider = CGImageGetDataProvider(image);
    if (provider == nullptr)
        return false;

    auto pixelData = CFRef<CFDataRef>(CGDataProviderCopyData(provider));
    if (!pixelData)
        return false;

    auto sourceStride = CGImageGetBytesPerRow(image);
    auto available = CFDataGetLength(pixelData);
    auto rowBytes = width * 4;
    if (sourceStride < static_cast<std::size_t>(rowBytes)
        || available < static_cast<CFIndex>(sourceStride) * height)
        return false;

    auto* bytes = CFDataGetBytePtr(pixelData);
    out.resize(rowBytes * height);
    auto* dst = out.data();
    for (auto y = 0; y < height; ++y)
        std::memcpy(dst + y * rowBytes,
                    bytes + static_cast<std::size_t>(y) * sourceStride,
                    rowBytes);

    if (alpha == kCGImageAlphaNoneSkipLast)
    {
        auto count = out.size();
        for (auto i = 3; i < count; i += 4)
            dst[i] = 255;
    }

    return true;
}
} // namespace

Image decodeImageBytes(const std::uint8_t* data, int size, std::string& error)
{
    if (data == nullptr || size <= 0)
    {
        error = "empty image data";
        return {};
    }

    auto cfData = CFRef<CFDataRef>(
        CFDataCreate(nullptr, data, static_cast<CFIndex>(size)));
    if (!cfData)
    {
        error = "could not wrap image bytes";
        return {};
    }

    auto source = CFRef<CGImageSourceRef>(
        CGImageSourceCreateWithData(cfData, nullptr));
    if (!source)
    {
        error = "unrecognized image format";
        return {};
    }

    auto image = CFRef<CGImageRef>(
        CGImageSourceCreateImageAtIndex(source, 0, nullptr));
    if (!image)
    {
        error = "could not decode image";
        return {};
    }

    return imageFromCGImage(image.get(), error);
}

ImageOrientation encodedImageOrientation(const std::uint8_t* data, int size)
{
    // Borrows data for this call only.
    auto cfData = CFRef<CFDataRef>(CFDataCreateWithBytesNoCopy(
        nullptr, data, static_cast<CFIndex>(size), kCFAllocatorNull));
    if (!cfData)
        return ImageOrientation::normal;

    auto source = CFRef<CGImageSourceRef>(
        CGImageSourceCreateWithData(cfData, nullptr));
    if (!source)
        return ImageOrientation::normal;

    auto properties = CFRef<CFDictionaryRef>(
        CGImageSourceCopyPropertiesAtIndex(source, 0, nullptr));
    if (!properties)
        return ImageOrientation::normal;

    auto* number = static_cast<CFNumberRef>(
        CFDictionaryGetValue(properties, kCGImagePropertyOrientation));
    auto value = 0;
    if (number == nullptr || CFGetTypeID(number) != CFNumberGetTypeID()
        || !CFNumberGetValue(number, kCFNumberIntType, &value))
        return ImageOrientation::normal;

    return imageOrientationFromExif(value);
}

Image imageFromCGImage(CGImageRef image, std::string& error)
{
    auto width = static_cast<int>(CGImageGetWidth(image));
    auto height = static_cast<int>(CGImageGetHeight(image));
    if (width <= 0 || height <= 0)
    {
        error = "image has zero dimensions";
        return {};
    }

    if (!isValidImageSize(width, height))
    {
        error = "image is too large";
        return {};
    }

    auto rgba = ImageData {};
    if (extractStraightRGBA(image, width, height, rgba))
        return Image(width, height, std::move(rgba));

    rgba.resize(width * height * 4);

    auto colorSpace = deviceRGB();
    auto bitmapInfo = static_cast<std::uint32_t>(kCGImageAlphaPremultipliedLast)
                      | static_cast<std::uint32_t>(kCGBitmapByteOrder32Big);

    auto context = CFRef<CGContextRef>(
        CGBitmapContextCreate(rgba.data(),
                              static_cast<std::size_t>(width),
                              static_cast<std::size_t>(height),
                              8,
                              static_cast<std::size_t>(width) * 4,
                              colorSpace,
                              bitmapInfo));
    if (!context)
    {
        error = "could not create RGBA bitmap context";
        return {};
    }

    CGContextSetBlendMode(context, kCGBlendModeCopy);
    CGContextDrawImage(context, CGRectMake(0, 0, width, height), image);

    unpremultiplyRgba8(rgba.data(), static_cast<std::size_t>(width) * height);
    return Image(width, height, std::move(rgba));
}

ImageData encodeImageBytes(const std::uint8_t* rgba,
                           int width,
                           int height,
                           ImageFormat format,
                           float quality,
                           std::string& error)
{
    auto byteCount = static_cast<std::size_t>(width)
                     * static_cast<std::size_t>(height) * 4;

    // Borrows rgba, which outlives the CGImage built below.
    auto provider = CFRef<CGDataProviderRef>(
        CGDataProviderCreateWithData(nullptr, rgba, byteCount, nullptr));
    if (!provider)
    {
        error = "could not wrap pixel buffer";
        return {};
    }

    auto colorSpace = deviceRGB();
    auto bitmapInfo = static_cast<std::uint32_t>(kCGImageAlphaLast)
                      | static_cast<std::uint32_t>(kCGBitmapByteOrder32Big);

    auto image = CFRef<CGImageRef>(
        CGImageCreate(static_cast<std::size_t>(width),
                      static_cast<std::size_t>(height),
                      8,
                      32,
                      static_cast<std::size_t>(width) * 4,
                      colorSpace,
                      bitmapInfo,
                      provider,
                      nullptr,
                      false,
                      kCGRenderingIntentDefault));
    if (!image)
    {
        error = "could not build CGImage from pixels";
        return {};
    }

    auto destData = CFRef<CFMutableDataRef>(CFDataCreateMutable(nullptr, 0));
    if (!destData)
    {
        error = "could not allocate output buffer";
        return {};
    }

    auto type = format == ImageFormat::png ? CFSTR("public.png")
                                           : CFSTR("public.jpeg");
    auto destination = CFRef<CGImageDestinationRef>(
        CGImageDestinationCreateWithData(destData, type, 1, nullptr));
    if (!destination)
    {
        error = "could not create image destination";
        return {};
    }

    auto properties = CFRef<CFDictionaryRef>();
    if (format == ImageFormat::jpeg)
    {
        auto clamped = static_cast<CGFloat>(std::clamp(quality, 0.f, 1.f));
        auto number = CFRef<CFNumberRef>(
            CFNumberCreate(nullptr, kCFNumberCGFloatType, &clamped));
        const void* keys[] = {kCGImageDestinationLossyCompressionQuality};
        const void* values[] = {number.get()};
        properties.reset(CFDictionaryCreate(nullptr,
                                            keys,
                                            values,
                                            1,
                                            &kCFTypeDictionaryKeyCallBacks,
                                            &kCFTypeDictionaryValueCallBacks));
    }

    CGImageDestinationAddImage(destination, image, properties.get());
    if (!CGImageDestinationFinalize(destination))
    {
        error = "image encoding failed";
        return {};
    }

    auto* bytes = CFDataGetBytePtr(destData);
    auto length = static_cast<std::size_t>(CFDataGetLength(destData));
    auto result = ImageData {};
    result.assign(bytes, bytes + length);
    return result;
}

} // namespace eacp::Graphics::detail
