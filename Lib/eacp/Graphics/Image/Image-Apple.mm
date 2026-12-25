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

// 8-bit straight RGBA or RGBX, whose bytes are taken with no colour conversion.
bool hasStraightRGBALayout(CGImageRef image)
{
    if (CGImageGetBitsPerComponent(image) != 8
        || CGImageGetBitsPerPixel(image) != 32)
        return false;

    auto info = CGImageGetBitmapInfo(image);
    auto order = info & kCGBitmapByteOrderMask;
    if (order != kCGBitmapByteOrderDefault && order != kCGBitmapByteOrder32Big)
        return false;

    auto alpha = CGImageGetAlphaInfo(image);
    return alpha == kCGImageAlphaLast || alpha == kCGImageAlphaNoneSkipLast;
}

struct StraightPixels
{
    explicit operator bool() const { return static_cast<bool>(data); }

    void copyRow(int y, std::uint8_t* out) const
    {
        auto* row =
            CFDataGetBytePtr(data.get()) + static_cast<std::size_t>(y) * stride;
        std::memcpy(out, row, static_cast<std::size_t>(width) * 4);

        if (ignoresAlpha)
            for (auto x = 0; x < width; ++x)
                out[x * 4 + 3] = 255;
    }

    CFRef<CFDataRef> data;
    std::size_t stride = 0;
    int width = 0;
    bool ignoresAlpha = false;
};

// Empty when the layout is not straight RGBA.
StraightPixels copyStraightPixels(CGImageRef image, int width, int height)
{
    if (!hasStraightRGBALayout(image))
        return {};

    auto* provider = CGImageGetDataProvider(image);
    if (provider == nullptr)
        return {};

    auto data = CFRef<CFDataRef>(CGDataProviderCopyData(provider));
    if (!data)
        return {};

    auto stride = CGImageGetBytesPerRow(image);
    if (stride < static_cast<std::size_t>(width) * 4
        || CFDataGetLength(data) < static_cast<CFIndex>(stride) * height)
        return {};

    auto ignoresAlpha = CGImageGetAlphaInfo(image) == kCGImageAlphaNoneSkipLast;
    return {std::move(data), stride, width, ignoresAlpha};
}

CFRef<CGImageSourceRef> sourceBorrowing(const std::uint8_t* data, int size)
{
    auto cfData = CFRef<CFDataRef>(CFDataCreateWithBytesNoCopy(
        nullptr, data, static_cast<CFIndex>(size), kCFAllocatorNull));
    if (!cfData)
        return {};

    return {CGImageSourceCreateWithData(cfData, nullptr)};
}

int positiveIntProperty(CFDictionaryRef properties, CFStringRef key)
{
    auto* number = static_cast<CFNumberRef>(CFDictionaryGetValue(properties, key));
    auto value = 0;
    if (number == nullptr || CFGetTypeID(number) != CFNumberGetTypeID()
        || !CFNumberGetValue(number, kCFNumberIntType, &value))
        return 0;

    return std::max(value, 0);
}

// The longest side at which neither side falls below `size`.
int longestSideCovering(ImageSize natural, ImageSize size)
{
    auto longest = std::int64_t {std::max(natural.width, natural.height)};
    auto forSide = [longest](std::int64_t side, std::int64_t naturalSide)
    { return (side * longest + naturalSide - 1) / naturalSide; };

    auto needed = std::max(forSide(size.width, natural.width),
                           forSide(size.height, natural.height));
    return static_cast<int>(std::min(needed, longest));
}

CFRef<CGImageRef> createThumbnail(CGImageSourceRef source, int longestSide)
{
    auto side = CFRef<CFNumberRef>(
        CFNumberCreate(nullptr, kCFNumberIntType, &longestSide));
    const void* keys[] = {kCGImageSourceCreateThumbnailFromImageAlways,
                          kCGImageSourceCreateThumbnailWithTransform,
                          kCGImageSourceShouldCache,
                          kCGImageSourceThumbnailMaxPixelSize};
    const void* values[] = {
        kCFBooleanTrue, kCFBooleanFalse, kCFBooleanFalse, side.get()};
    auto options =
        CFRef<CFDictionaryRef>(CFDictionaryCreate(nullptr,
                                                  keys,
                                                  values,
                                                  4,
                                                  &kCFTypeDictionaryKeyCallBacks,
                                                  &kCFTypeDictionaryValueCallBacks));

    return {CGImageSourceCreateThumbnailAtIndex(source, 0, options)};
}

bool declaresAlpha(CGImageRef image)
{
    auto alpha = CGImageGetAlphaInfo(image);
    return alpha != kCGImageAlphaNone && alpha != kCGImageAlphaNoneSkipLast
           && alpha != kCGImageAlphaNoneSkipFirst;
}

bool isOpaque(const Image& image)
{
    const auto& pixels = image.pixels();
    for (auto i = 3; i < pixels.size(); i += 4)
        if (pixels[i] != 255)
            return false;

    return true;
}

constexpr auto thumbnailOversampling = 2;
constexpr auto smallestPixelCountToProbeForOpacity = std::int64_t {1024 * 1024};

bool isWorthAThumbnail(CGImageRef full, ImageSize natural, ImageSize target)
{
    if (target.width > natural.width / thumbnailOversampling
        || target.height > natural.height / thumbnailOversampling)
        return false;

    return !declaresAlpha(full)
           || std::int64_t {natural.width} * natural.height
                  >= smallestPixelCountToProbeForOpacity;
}

// Invalid when the image is translucent, whose colours ImageIO averages without
// weighing them by alpha. `full` is only inspected and stays undecoded.
Image decodeThroughThumbnail(CGImageSourceRef source,
                             CGImageRef full,
                             ImageSize natural,
                             ImageSize target)
{
    if (!isWorthAThumbnail(full, natural, target))
        return {};

    auto oversampled = ImageSize {target.width * thumbnailOversampling,
                                  target.height * thumbnailOversampling};
    auto thumbnail =
        createThumbnail(source, longestSideCovering(natural, oversampled));
    if (!thumbnail)
        return {};

    if (hasStraightRGBALayout(full))
        thumbnail.reset(CGImageCreateCopyWithColorSpace(thumbnail, deviceRGB()));
    if (!thumbnail)
        return {};

    auto ignored = std::string {};
    auto image = imageFromCGImage(thumbnail.get(), ignored);
    if (image.width() < target.width || image.height() < target.height
        || !isOpaque(image))
        return {};

    return downscaleByArea(image, target);
}

Image decodeInFullThenDownscale(CGImageRef full,
                                ImageSize natural,
                                ImageSize target,
                                std::string& error)
{
    if (isValidImageSize(natural.width, natural.height))
        if (auto straight =
                copyStraightPixels(full, natural.width, natural.height))
        {
            auto row = ImageData(natural.width * 4);
            auto downscaler = AreaDownscaler {natural, target};
            for (auto y = 0; y < natural.height; ++y)
            {
                straight.copyRow(y, row.data());
                downscaler.addRow(row.data());
            }

            return downscaler.finish();
        }

    auto image = imageFromCGImage(full, error);
    return image ? downscaleByArea(image, target) : image;
}
} // namespace

Image decodeImageBytes(const std::uint8_t* data,
                       int size,
                       ImageSize minimumStoredSize,
                       std::string& error)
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

    auto natural = ImageSize {static_cast<int>(CGImageGetWidth(image)),
                              static_cast<int>(CGImageGetHeight(image))};
    auto target = coveringImageSize(natural, minimumStoredSize);
    if (target == natural)
        return imageFromCGImage(image.get(), error);

    if (auto reduced = decodeThroughThumbnail(source, image, natural, target))
        return reduced;

    return decodeInFullThenDownscale(image, natural, target, error);
}

ImageSize encodedImageSize(const std::uint8_t* data, int size)
{
    auto source = sourceBorrowing(data, size);
    if (!source)
        return {};

    auto properties = CFRef<CFDictionaryRef>(
        CGImageSourceCopyPropertiesAtIndex(source, 0, nullptr));
    if (!properties)
        return {};

    auto natural =
        ImageSize {positiveIntProperty(properties, kCGImagePropertyPixelWidth),
                   positiveIntProperty(properties, kCGImagePropertyPixelHeight)};
    return natural.isValid() ? natural : ImageSize {};
}

ImageOrientation encodedImageOrientation(const std::uint8_t* data, int size)
{
    auto source = sourceBorrowing(data, size);
    if (!source)
        return ImageOrientation::normal;

    auto properties = CFRef<CFDictionaryRef>(
        CGImageSourceCopyPropertiesAtIndex(source, 0, nullptr));
    if (!properties)
        return ImageOrientation::normal;

    return imageOrientationFromExif(
        positiveIntProperty(properties, kCGImagePropertyOrientation));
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

    auto rgba = ImageData(width * height * 4);
    if (auto straight = copyStraightPixels(image, width, height))
    {
        for (auto y = 0; y < height; ++y)
            straight.copyRow(y, rgba.data() + y * width * 4);

        return Image(width, height, std::move(rgba));
    }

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
