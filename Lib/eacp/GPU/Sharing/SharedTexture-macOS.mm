#import <IOSurface/IOSurface.h>

#include "SharedTexture.h"

#include "../Device/Device.h"

#include <eacp/Core/ObjC/CFRef.h>

namespace eacp::GPU
{
namespace
{
constexpr int maxSharedTextureExtent = 16384;
constexpr int sharedTextureTexelBytes = 4;
constexpr auto sharedTexturePixelFormat = (std::uint32_t) 'BGRA';

bool isShareableExtent(std::size_t extent)
{
    return extent > 0 && extent <= (std::size_t) maxSharedTextureExtent;
}

IOSurfaceRef createSharedSurface(int width, int height)
{
    if (width < 1 || height < 1 || !isShareableExtent((std::size_t) width)
        || !isShareableExtent((std::size_t) height))
        return nullptr;

    const auto rowBytes = IOSurfaceAlignProperty(
        kIOSurfaceBytesPerRow, (std::size_t) (width * sharedTextureTexelBytes));
    const auto totalBytes = IOSurfaceAlignProperty(kIOSurfaceAllocSize,
                                                   rowBytes * (std::size_t) height);

    @autoreleasepool
    {
        NSDictionary* properties = @{
            (__bridge NSString*) kIOSurfaceWidth : @(width),
            (__bridge NSString*) kIOSurfaceHeight : @(height),
            (__bridge NSString*) kIOSurfacePixelFormat : @(sharedTexturePixelFormat),
            (__bridge NSString*)
            kIOSurfaceBytesPerElement : @(sharedTextureTexelBytes),
            (__bridge NSString*) kIOSurfaceBytesPerRow : @(rowBytes),
            (__bridge NSString*) kIOSurfaceAllocSize : @(totalBytes)
        };

        return IOSurfaceCreate((__bridge CFDictionaryRef) properties);
    }
}

IOSurfaceRef retainSharedSurface(void* nativeMemory)
{
    auto surface = (IOSurfaceRef) nativeMemory;

    if (surface != nullptr)
        CFRetain(surface);

    return surface;
}

bool isShareableSurface(IOSurfaceRef surface)
{
    if (surface == nullptr)
        return false;

    const auto width = IOSurfaceGetWidth(surface);
    const auto height = IOSurfaceGetHeight(surface);

    if (!isShareableExtent(width) || !isShareableExtent(height))
        return false;

    const auto rowBytes = IOSurfaceGetBytesPerRow(surface);

    return IOSurfaceGetPixelFormat(surface) == sharedTexturePixelFormat
           && IOSurfaceGetPlaneCount(surface) == 0
           && IOSurfaceGetBytesPerElement(surface)
                  == (std::size_t) sharedTextureTexelBytes
           && rowBytes >= width * (std::size_t) sharedTextureTexelBytes
           && IOSurfaceGetAllocSize(surface) / rowBytes >= height;
}
} // namespace

struct SharedTexture::Native
{
    Native(Device& device, IOSurfaceRef ownedSurface)
        : surface(ownedSurface)
        , texture(device,
                  Texture::SharedMemory {
                      isShareableSurface(ownedSurface) ? ownedSurface : nullptr})
    {
    }

    CFRef<IOSurfaceRef> surface;
    Texture texture;
};

SharedTexture::SharedTexture(Device& device, int width, int height)
    : impl(device, createSharedSurface(width, height))
{
}

SharedTexture::SharedTexture(Device& device, void* nativeMemory)
    : impl(device, retainSharedSurface(nativeMemory))
{
}

bool SharedTexture::isSupported()
{
    return true;
}

bool SharedTexture::isValid() const
{
    return impl->texture.isValid();
}

int SharedTexture::width() const
{
    return impl->texture.width();
}

int SharedTexture::height() const
{
    return impl->texture.height();
}

const Texture& SharedTexture::texture() const
{
    return impl->texture;
}

void* SharedTexture::nativeMemory() const
{
    return isValid() ? impl->surface.get() : nullptr;
}
} // namespace eacp::GPU
