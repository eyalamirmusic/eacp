#import <Accelerate/Accelerate.h>
#import <CoreGraphics/CoreGraphics.h>
#import <ImageIO/ImageIO.h>
#include <algorithm>
#include <memory>
#include <sys/mman.h>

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

std::size_t rgbaStride(ImageSize size)
{
    return static_cast<std::size_t>(size.width) * 4;
}

std::size_t rgbaByteCount(ImageSize size)
{
    return rgbaStride(size) * size.height;
}

struct Unmapper
{
    void operator()(std::uint8_t* pixels) const { munmap(pixels, byteCount); }

    std::size_t byteCount = 0;
};

using MappedPixels = std::unique_ptr<std::uint8_t[], Unmapper>;

// For full-size intermediates: malloc keeps large freed blocks resident, while
// unmapping returns the memory at once. Null on failure.
MappedPixels mapPixels(ImageSize size)
{
    auto byteCount = rgbaByteCount(size);
    auto* pixels = mmap(nullptr,
                        byteCount,
                        PROT_READ | PROT_WRITE,
                        MAP_ANON | MAP_PRIVATE,
                        -1,
                        0);
    if (pixels == MAP_FAILED)
        return {};

    return {static_cast<std::uint8_t*>(pixels), Unmapper {byteCount}};
}

// False when the layout is not straight RGBA. vImage fills `rgba` directly, where
// CGDataProviderCopyData would grow a large malloc block.
bool copyStraightPixels(CGImageRef image, ImageSize size, std::uint8_t* rgba)
{
    if (!hasStraightRGBALayout(image))
        return false;

    auto format = vImage_CGImageFormat {};
    format.bitsPerComponent = 8;
    format.bitsPerPixel = 32;
    format.colorSpace = CGImageGetColorSpace(image);
    format.bitmapInfo = CGImageGetBitmapInfo(image);
    format.decode = CGImageGetDecode(image);
    format.renderingIntent = CGImageGetRenderingIntent(image);

    auto buffer = vImage_Buffer {rgba,
                                 static_cast<vImagePixelCount>(size.height),
                                 static_cast<vImagePixelCount>(size.width),
                                 rgbaStride(size)};
    if (vImageBuffer_InitWithCGImage(
            &buffer, &format, nullptr, image, kvImageNoAllocate)
        != kvImageNoError)
        return false;

    if (CGImageGetAlphaInfo(image) == kCGImageAlphaNoneSkipLast)
        for (auto i = std::size_t {3}; i < rgbaByteCount(size); i += 4)
            rgba[i] = 255;

    return true;
}

bool drawPixels(CGImageRef image,
                ImageSize size,
                std::uint8_t* rgba,
                std::string& error)
{
    auto colorSpace = deviceRGB();
    auto bitmapInfo = static_cast<std::uint32_t>(kCGImageAlphaPremultipliedLast)
                      | static_cast<std::uint32_t>(kCGBitmapByteOrder32Big);

    auto context = CFRef<CGContextRef>(
        CGBitmapContextCreate(rgba,
                              static_cast<std::size_t>(size.width),
                              static_cast<std::size_t>(size.height),
                              8,
                              rgbaStride(size),
                              colorSpace,
                              bitmapInfo));
    if (!context)
    {
        error = "could not create RGBA bitmap context";
        return false;
    }

    CGContextSetBlendMode(context, kCGBlendModeCopy);
    CGContextDrawImage(context, CGRectMake(0, 0, size.width, size.height), image);

    unpremultiplyRgba8(rgba, static_cast<std::size_t>(size.width) * size.height);
    return true;
}

bool readPixels(CGImageRef image,
                ImageSize size,
                std::uint8_t* rgba,
                std::string& error)
{
    return copyStraightPixels(image, size, rgba)
           || drawPixels(image, size, rgba, error);
}

ImageSize sizeOf(CGImageRef image)
{
    return {static_cast<int>(CGImageGetWidth(image)),
            static_cast<int>(CGImageGetHeight(image))};
}

bool isReadableSize(ImageSize size, std::string& error)
{
    if (!size.isValid())
        error = "image has zero dimensions";
    else if (!isValidImageSize(size.width, size.height))
        error = "image is too large";
    else
        return true;

    return false;
}

// Null on failure, with error set.
MappedPixels readMappedPixels(CGImageRef image, ImageSize size, std::string& error)
{
    if (!isReadableSize(size, error))
        return {};

    auto pixels = mapPixels(size);
    if (!pixels)
        error = "could not allocate the decoded pixels";
    else if (!readPixels(image, size, pixels.get(), error))
        pixels.reset();

    return pixels;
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

bool isOpaque(const std::uint8_t* rgba, ImageSize size)
{
    for (auto i = std::size_t {3}; i < rgbaByteCount(size); i += 4)
        if (rgba[i] != 255)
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

    auto size = sizeOf(thumbnail);
    if (size.width < target.width || size.height < target.height)
        return {};

    auto ignored = std::string {};
    auto pixels = readMappedPixels(thumbnail, size, ignored);
    if (!pixels || !isOpaque(pixels.get(), size))
        return {};

    return downscaleByArea(pixels.get(), rgbaStride(size), size, target);
}

Image decodeInFullThenDownscale(CGImageRef full,
                                ImageSize natural,
                                ImageSize target,
                                std::string& error)
{
    auto pixels = readMappedPixels(full, natural, error);
    if (!pixels)
        return {};

    return downscaleByArea(pixels.get(), rgbaStride(natural), natural, target);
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

    auto natural = sizeOf(image);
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
    auto size = sizeOf(image);
    if (!isReadableSize(size, error))
        return {};

    auto rgba = ImageData(size.width * size.height * 4);
    if (!readPixels(image, size, rgba.data(), error))
        return {};

    return Image(size.width, size.height, std::move(rgba));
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
