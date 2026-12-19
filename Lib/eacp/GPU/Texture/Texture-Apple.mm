#import <CoreVideo/CoreVideo.h>
#import <Metal/Metal.h>

#include "Texture.h"

#include "../Device/Device.h"
#include "../Device/MetalErrors-Apple.h"
#include "MipChain.h"
#include "TextureShape.h"

#include <eacp/Core/ObjC/CFRef.h>
#include <eacp/Core/ObjC/ObjC.h>

#include <cmath>
#include <cstring>

namespace eacp::GPU
{
namespace
{
constexpr int levelViewSliceCount = -1;
constexpr int arrayViewSliceCount = -2;

MTLPixelFormat toMetalBlockFormat(TextureFormat format)
{
    if (@available(macOS 11.0, iOS 16.4, *))
    {
        switch (format)
        {
            case TextureFormat::BC1RGBA:
                return MTLPixelFormatBC1_RGBA;
            case TextureFormat::BC2RGBA:
                return MTLPixelFormatBC2_RGBA;
            case TextureFormat::BC3RGBA:
                return MTLPixelFormatBC3_RGBA;
            case TextureFormat::BC7RGBA:
                return MTLPixelFormatBC7_RGBAUnorm;
            case TextureFormat::BC1RGBASrgb:
                return MTLPixelFormatBC1_RGBA_sRGB;
            case TextureFormat::BC2RGBASrgb:
                return MTLPixelFormatBC2_RGBA_sRGB;
            case TextureFormat::BC3RGBASrgb:
                return MTLPixelFormatBC3_RGBA_sRGB;
            case TextureFormat::BC7RGBASrgb:
                return MTLPixelFormatBC7_RGBAUnorm_sRGB;
            case TextureFormat::BC4RUnorm:
                return MTLPixelFormatBC4_RUnorm;
            case TextureFormat::BC4RSnorm:
                return MTLPixelFormatBC4_RSnorm;
            case TextureFormat::BC5RGUnorm:
                return MTLPixelFormatBC5_RGUnorm;
            case TextureFormat::BC5RGSnorm:
                return MTLPixelFormatBC5_RGSnorm;
            case TextureFormat::BC6HRGBUfloat:
                return MTLPixelFormatBC6H_RGBUfloat;

            case TextureFormat::RGBA8Unorm:
            case TextureFormat::BGRA8Unorm:
            case TextureFormat::R8Unorm:
            case TextureFormat::RG8Unorm:
            case TextureFormat::RGBA16Float:
            case TextureFormat::RGBA32Float:
            case TextureFormat::R32Float:
            case TextureFormat::R16Float:
            case TextureFormat::RG16Float:
            case TextureFormat::RG32Float:
            case TextureFormat::R16Unorm:
            case TextureFormat::R32Uint:
            case TextureFormat::RGBA8UnormSrgb:
            case TextureFormat::BGRA8UnormSrgb:
            case TextureFormat::RG16Unorm:
            case TextureFormat::RGBA16Unorm:
            case TextureFormat::RGB10A2Unorm:
            case TextureFormat::RG11B10Float:
            case TextureFormat::RGB9E5Float:
            case TextureFormat::R8Uint:
            case TextureFormat::RG8Uint:
            case TextureFormat::RGBA8Uint:
            case TextureFormat::R16Uint:
            case TextureFormat::RG16Uint:
            case TextureFormat::RGBA16Uint:
            case TextureFormat::RG32Uint:
            case TextureFormat::RGBA32Uint:
            case TextureFormat::R8Sint:
            case TextureFormat::RG8Sint:
            case TextureFormat::RGBA8Sint:
            case TextureFormat::R16Sint:
            case TextureFormat::RG16Sint:
            case TextureFormat::RGBA16Sint:
            case TextureFormat::R32Sint:
            case TextureFormat::RG32Sint:
            case TextureFormat::RGBA32Sint:
                break;
        }
    }

    return MTLPixelFormatInvalid;
}

MTLPixelFormat toMetalFormat(TextureFormat format)
{
    switch (format)
    {
        case TextureFormat::RGBA8Unorm:
            return MTLPixelFormatRGBA8Unorm;
        case TextureFormat::BGRA8Unorm:
            return MTLPixelFormatBGRA8Unorm;
        case TextureFormat::R8Unorm:
            return MTLPixelFormatR8Unorm;
        case TextureFormat::RG8Unorm:
            return MTLPixelFormatRG8Unorm;
        case TextureFormat::RGBA16Float:
            return MTLPixelFormatRGBA16Float;
        case TextureFormat::RGBA32Float:
            return MTLPixelFormatRGBA32Float;
        case TextureFormat::R32Float:
            return MTLPixelFormatR32Float;
        case TextureFormat::R16Float:
            return MTLPixelFormatR16Float;
        case TextureFormat::RG16Float:
            return MTLPixelFormatRG16Float;
        case TextureFormat::RG32Float:
            return MTLPixelFormatRG32Float;
        case TextureFormat::R16Unorm:
            return MTLPixelFormatR16Unorm;
        case TextureFormat::R32Uint:
            return MTLPixelFormatR32Uint;
        case TextureFormat::RGBA8UnormSrgb:
            return MTLPixelFormatRGBA8Unorm_sRGB;
        case TextureFormat::BGRA8UnormSrgb:
            return MTLPixelFormatBGRA8Unorm_sRGB;
        case TextureFormat::RG16Unorm:
            return MTLPixelFormatRG16Unorm;
        case TextureFormat::RGBA16Unorm:
            return MTLPixelFormatRGBA16Unorm;
        case TextureFormat::RGB10A2Unorm:
            return MTLPixelFormatRGB10A2Unorm;
        case TextureFormat::RG11B10Float:
            return MTLPixelFormatRG11B10Float;
        case TextureFormat::RGB9E5Float:
            return MTLPixelFormatRGB9E5Float;
        case TextureFormat::R8Uint:
            return MTLPixelFormatR8Uint;
        case TextureFormat::RG8Uint:
            return MTLPixelFormatRG8Uint;
        case TextureFormat::RGBA8Uint:
            return MTLPixelFormatRGBA8Uint;
        case TextureFormat::R16Uint:
            return MTLPixelFormatR16Uint;
        case TextureFormat::RG16Uint:
            return MTLPixelFormatRG16Uint;
        case TextureFormat::RGBA16Uint:
            return MTLPixelFormatRGBA16Uint;
        case TextureFormat::RG32Uint:
            return MTLPixelFormatRG32Uint;
        case TextureFormat::RGBA32Uint:
            return MTLPixelFormatRGBA32Uint;
        case TextureFormat::R8Sint:
            return MTLPixelFormatR8Sint;
        case TextureFormat::RG8Sint:
            return MTLPixelFormatRG8Sint;
        case TextureFormat::RGBA8Sint:
            return MTLPixelFormatRGBA8Sint;
        case TextureFormat::R16Sint:
            return MTLPixelFormatR16Sint;
        case TextureFormat::RG16Sint:
            return MTLPixelFormatRG16Sint;
        case TextureFormat::RGBA16Sint:
            return MTLPixelFormatRGBA16Sint;
        case TextureFormat::R32Sint:
            return MTLPixelFormatR32Sint;
        case TextureFormat::RG32Sint:
            return MTLPixelFormatRG32Sint;
        case TextureFormat::RGBA32Sint:
            return MTLPixelFormatRGBA32Sint;

        case TextureFormat::BC1RGBA:
        case TextureFormat::BC2RGBA:
        case TextureFormat::BC3RGBA:
        case TextureFormat::BC7RGBA:
        case TextureFormat::BC1RGBASrgb:
        case TextureFormat::BC2RGBASrgb:
        case TextureFormat::BC3RGBASrgb:
        case TextureFormat::BC7RGBASrgb:
        case TextureFormat::BC4RUnorm:
        case TextureFormat::BC4RSnorm:
        case TextureFormat::BC5RGUnorm:
        case TextureFormat::BC5RGSnorm:
        case TextureFormat::BC6HRGBUfloat:
            return toMetalBlockFormat(format);
    }

    return MTLPixelFormatInvalid;
}

bool toMetalFormat(CVPixelBufferRef pixelBuffer, MTLPixelFormat& out)
{
    switch (CVPixelBufferGetPixelFormatType(pixelBuffer))
    {
        case kCVPixelFormatType_32BGRA:
            out = MTLPixelFormatBGRA8Unorm;
            return true;
        case kCVPixelFormatType_32RGBA:
            out = MTLPixelFormatRGBA8Unorm;
            return true;
        default:
            return false;
    }
}

MTLTextureType toMetalTextureType(TextureType kind)
{
    switch (kind)
    {
        case TextureType::TwoD:
            return MTLTextureType2D;
        case TextureType::Cube:
            return MTLTextureTypeCube;
        case TextureType::TwoDArray:
            return MTLTextureType2DArray;
        case TextureType::CubeArray:
            return MTLTextureTypeCubeArray;
        case TextureType::ThreeD:
            return MTLTextureType3D;
    }

    return MTLTextureType2D;
}

ObjC::Ptr<MTLTextureDescriptor> describeShape(const TextureShape& shape,
                                              MTLPixelFormat format)
{
    auto descriptor = ObjC::makePtr<MTLTextureDescriptor>();
    auto* metal = descriptor.get();
    metal.textureType = toMetalTextureType(shape.kind);
    metal.pixelFormat = format;
    metal.width = (NSUInteger) shape.width;
    metal.height = (NSUInteger) shape.height;
    metal.depth = (NSUInteger) shape.depth;
    metal.arrayLength = (NSUInteger) shape.layers;
    metal.mipmapLevelCount = (NSUInteger) shape.levels;
    return descriptor;
}

struct SubresourceViewKey
{
    int level = 0;
    int levelCount = 0;
    int slice = 0;
    int sliceCount = 0;

    bool operator==(const SubresourceViewKey&) const = default;
};

bool canGenerateMipsOnDevice(TextureFormat format)
{
    switch (format)
    {
        case TextureFormat::RGBA8Unorm:
        case TextureFormat::BGRA8Unorm:
        case TextureFormat::R8Unorm:
        case TextureFormat::RG8Unorm:
        case TextureFormat::RGBA16Float:
            return true;
        default:
            return false;
    }
}
} // namespace

MTLPixelFormat metalTextureFormat(TextureFormat format)
{
    return toMetalFormat(format);
}

struct Texture::Native
{
    Native(Device& deviceToUse,
           const TextureDescriptor& descriptor,
           const void* pixels,
           InitialData initialData)
        : device(&deviceToUse)
        , width(descriptor.width)
        , height(descriptor.height)
        , format(descriptor.format)
        , renderTarget(descriptor.renderTarget)
        , computeWrite(descriptor.computeWrite)
    {
        auto metalDevice = (__bridge id<MTLDevice>) deviceToUse.nativeDevice();

        if (metalDevice == nil)
            return;

        const auto resolved = resolveTextureShape(descriptor, initialData);

        if (!resolved)
            return;

        shape = *resolved;
        levels = shape.levels;

        if (renderTarget && descriptor.sampleCount > 1)
        {
            if (!deviceToUse.supportsSampleCount(descriptor.sampleCount))
                return;

            samples = descriptor.sampleCount;
        }

        if (computeWrite && !deviceToUse.supportsComputeWrite(descriptor.format))
            return;

        if (!isRenderableFormat(format) && (renderTarget || computeWrite))
            return;

        if (isCompressedFormat(format) && !deviceToUse.supportsBlockCompression())
            return;

        if (shape.kind == TextureType::CubeArray && !deviceToUse.supportsCubeArrays())
            return;

        deviceChain = shape.buildsChain() && descriptor.mipmapsOnDevice
                      && canGenerateMipsOnDevice(format);

        auto ownedDescriptor = describeShape(shape, toMetalFormat(descriptor.format));
        auto* textureDescriptor = ownedDescriptor.get();
        textureDescriptor.usage = MTLTextureUsageShaderRead;

        if (renderTarget)
        {
            textureDescriptor.usage |= MTLTextureUsageRenderTarget;
            textureDescriptor.storageMode = MTLStorageModePrivate;
        }

        if (computeWrite)
            textureDescriptor.usage |= MTLTextureUsageShaderWrite;

        texture = [metalDevice newTextureWithDescriptor:textureDescriptor];

        if (samples > 1 && texture.get() != nil)
        {
            makeMultisampleTexture(metalDevice, toMetalFormat(descriptor.format));

            if (multisampleTexture.get() == nil)
            {
                texture.release();
                return;
            }
        }

        if (renderTarget
            && (descriptor.depth || descriptor.stencil
                || descriptor.sampleableDepth)
            && texture.get() != nil)
            makeDepthTexture(metalDevice,
                             descriptor.stencil,
                             descriptor.sampleableDepth);

        if (texture.get() != nil && pixels != nullptr)
            update(pixels, 0);
    }

    void makeMultisampleTexture(id<MTLDevice> metalDevice, MTLPixelFormat format)
    {
        auto descriptor =
            [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
                                                               width:(NSUInteger) width
                                                              height:(NSUInteger) height
                                                           mipmapped:NO];

        descriptor.textureType = MTLTextureType2DMultisample;
        descriptor.sampleCount = (NSUInteger) samples;
        descriptor.usage = MTLTextureUsageRenderTarget;
        descriptor.storageMode = MTLStorageModePrivate;

        multisampleTexture = [metalDevice newTextureWithDescriptor:descriptor];
    }

    void makeDepthTexture(id<MTLDevice> metalDevice,
                          bool withStencil,
                          bool sampleable)
    {
        const auto format = withStencil ? MTLPixelFormatDepth32Float_Stencil8
                                        : MTLPixelFormatDepth32Float;

        auto ownedDescriptor = describeShape(shape, format);
        auto* depthDescriptor = ownedDescriptor.get();

        depthDescriptor.usage = MTLTextureUsageRenderTarget;

        if (sampleable && samples == 1)
            depthDescriptor.usage |= MTLTextureUsageShaderRead;

        if (samples > 1)
        {
            depthDescriptor.textureType = MTLTextureType2DMultisample;
            depthDescriptor.sampleCount = (NSUInteger) samples;
        }

        depthDescriptor.storageMode = MTLStorageModePrivate;

        depthTexture = [metalDevice newTextureWithDescriptor:depthDescriptor];

        if (depthTexture.get() == nil)
            return;

        if (sampleable && samples > 1)
        {
            depthDescriptor.textureType = MTLTextureType2D;
            depthDescriptor.mipmapLevelCount = 1;
            depthDescriptor.sampleCount = 1;
            depthDescriptor.usage =
                MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;

            resolvedDepthTexture =
                [metalDevice newTextureWithDescriptor:depthDescriptor];

            sampleableDepth = resolvedDepthTexture.get() != nil;
            return;
        }

        sampleableDepth = sampleable;
    }

    // cvTexture owns the IOSurface mapping for the texture's lifetime.
    Native(Device& deviceToUse, void* pixelBufferHandle)
        : device(&deviceToUse)
    {
        auto metalDevice = (__bridge id<MTLDevice>) deviceToUse.nativeDevice();
        auto cache = (CVMetalTextureCacheRef) deviceToUse.nativeTextureCache();
        auto pixelBuffer = (CVPixelBufferRef) pixelBufferHandle;

        if (metalDevice == nil || cache == nullptr || pixelBuffer == nullptr)
            return;

        MTLPixelFormat metalFormat;

        if (!toMetalFormat(pixelBuffer, metalFormat))
            return;

        width = (int) CVPixelBufferGetWidth(pixelBuffer);
        height = (int) CVPixelBufferGetHeight(pixelBuffer);
        shape.width = width;
        shape.height = height;

        CVMetalTextureRef mapped = nullptr;
        auto status = CVMetalTextureCacheCreateTextureFromImage(kCFAllocatorDefault,
                                                                cache,
                                                                pixelBuffer,
                                                                nullptr,
                                                                metalFormat,
                                                                (size_t) width,
                                                                (size_t) height,
                                                                0,
                                                                &mapped);

        if (status != kCVReturnSuccess || mapped == nullptr)
            return;

        cvTexture.reset(mapped);

        // Retained: the CVMetalTexture owns it and the Ptr releases it.
        texture.reset(CVMetalTextureGetTexture(mapped));
    }

    void update(const void* pixels, int bytesPerRow)
    {
        if (texture.get() == nil)
            return;

        const auto plan =
            planWholeUpload(shapeToUpload(), format, pixels, bytesPerRow);

        if (!plan.valid)
            return;

        upload(plan.uploads);

        if (deviceChain)
            generateLevelsOnDevice();
    }

    TextureShape shapeToUpload() const
    {
        if (!deviceChain)
            return shape;

        auto levelZero = shape;
        levelZero.levels = 1;
        return levelZero;
    }

    void upload(const Vector<SubresourceUpload>& uploads)
    {
        if (texture.get() == nil)
            return;

        if (renderTarget)
        {
            uploadThroughBlit(uploads);
            return;
        }

        for (const auto& each: uploads)
            replaceRegion(each);
    }

    void replaceRegion(const SubresourceUpload& upload)
    {
        const auto bytesPerImage = shape.isVolume() ? upload.bytesPerImage : 0;

        [texture.get() replaceRegion:MTLRegionMake3D((NSUInteger) upload.x,
                                                     (NSUInteger) upload.y,
                                                     (NSUInteger) upload.z,
                                                     (NSUInteger) upload.width,
                                                     (NSUInteger) upload.height,
                                                     (NSUInteger) upload.depth)
                         mipmapLevel:(NSUInteger) upload.level
                               slice:(NSUInteger) upload.slice
                           withBytes:upload.pixels
                         bytesPerRow:(NSUInteger) upload.bytesPerRow
                       bytesPerImage:(NSUInteger) bytesPerImage];
    }

    void uploadThroughBlit(const Vector<SubresourceUpload>& uploads)
    {
        auto metalDevice = (__bridge id<MTLDevice>) device->nativeDevice();
        auto queue = (__bridge id<MTLCommandQueue>) device->nativeQueue();

        if (metalDevice == nil || queue == nil)
            return;

        @autoreleasepool
        {
            auto commandBuffer = [queue commandBuffer];
            Detail::reportFailureOf(commandBuffer);
            auto blit = [commandBuffer blitCommandEncoder];

            for (const auto& each: uploads)
                blitUpload(metalDevice, blit, each);

            [blit endEncoding];
            [commandBuffer commit];
        }
    }

    void generateLevelsOnDevice()
    {
        auto queue = (__bridge id<MTLCommandQueue>) device->nativeQueue();

        if (queue == nil)
            return;

        @autoreleasepool
        {
            auto commandBuffer = [queue commandBuffer];
            Detail::reportFailureOf(commandBuffer);
            auto blit = [commandBuffer blitCommandEncoder];

            [blit generateMipmapsForTexture:(id<MTLTexture>) texture.get()];
            [blit endEncoding];
            [commandBuffer commit];

            device->trackSubmittedWork((__bridge void*) commandBuffer);
        }
    }

    void blitUpload(id<MTLDevice> metalDevice,
                    id<MTLBlitCommandEncoder> blit,
                    const SubresourceUpload& upload)
    {
        const auto rowBytes = levelBytesPerRow(format, upload.width);
        const auto rows = levelRows(format, upload.height);
        const auto imageBytes = (NSUInteger) rowBytes * (NSUInteger) rows;

        auto ownedStaging = ObjC::Ptr<NSObject<MTLBuffer>> {[metalDevice
            newBufferWithLength:imageBytes * (NSUInteger) upload.depth
                        options:MTLResourceStorageModeShared]};
        auto staging = (id<MTLBuffer>) ownedStaging.get();

        if (staging == nil)
            return;

        auto* out = (unsigned char*) [staging contents];
        const auto* in = (const unsigned char*) upload.pixels;

        for (auto image = 0; image < upload.depth; ++image)
            for (auto row = 0; row < rows; ++row)
                std::memcpy(out + (NSUInteger) image * imageBytes
                                + (NSUInteger) row * (NSUInteger) rowBytes,
                            in + (std::size_t) image * (std::size_t) upload.bytesPerImage
                                + (std::size_t) row * (std::size_t) upload.bytesPerRow,
                            (std::size_t) rowBytes);

        [blit copyFromBuffer:staging
                   sourceOffset:0
              sourceBytesPerRow:(NSUInteger) rowBytes
            sourceBytesPerImage:imageBytes
                     sourceSize:MTLSizeMake((NSUInteger) upload.width,
                                            (NSUInteger) upload.height,
                                            (NSUInteger) upload.depth)
                      toTexture:texture.get()
               destinationSlice:(NSUInteger) upload.slice
               destinationLevel:(NSUInteger) upload.level
              destinationOrigin:MTLOriginMake((NSUInteger) upload.x,
                                              (NSUInteger) upload.y,
                                              (NSUInteger) upload.z)];
    }

    bool takesLevelZeroRegions() const
    {
        return shape.kind == TextureType::TwoD && !isCompressedFormat(format);
    }

    static TextureRegion levelZeroRegion(int x,
                                         int y,
                                         int regionWidth,
                                         int regionHeight,
                                         int bytesPerRow)
    {
        auto region = TextureRegion {};
        region.origin = {x, y, 0};
        region.size = {regionWidth, regionHeight, 1};
        region.bytesPerRow = bytesPerRow;
        return region;
    }

    void updateRegion(int x,
                      int y,
                      int regionWidth,
                      int regionHeight,
                      const void* pixels,
                      int bytesPerRow)
    {
        if (regionWidth <= 0 || regionHeight <= 0 || !takesLevelZeroRegions())
            return;

        update(levelZeroRegion(x, y, regionWidth, regionHeight, bytesPerRow),
               pixels);
    }

    void update(const TextureRegion& region, const void* pixels)
    {
        if (texture.get() == nil)
            return;

        if (auto upload = planRegionUpload(shape, format, region, pixels))
            this->upload(Vector<SubresourceUpload> {*upload});
    }

    void readRegion(int x,
                    int y,
                    int regionWidth,
                    int regionHeight,
                    void* dst,
                    int bytesPerRow) const
    {
        if (regionWidth <= 0 || regionHeight <= 0 || !takesLevelZeroRegions())
            return;

        read(levelZeroRegion(x, y, regionWidth, regionHeight, bytesPerRow), dst);
    }

    void read(const TextureRegion& region, void* dst) const
    {
        auto source = (id<MTLTexture>) texture.get();

        if (source == nil || device == nullptr)
            return;

        const auto plan = planRegionRead(shape, format, region, dst);

        if (!plan)
            return;

        auto metalDevice = (__bridge id<MTLDevice>) device->nativeDevice();
        auto queue = (__bridge id<MTLCommandQueue>) device->nativeQueue();

        if (metalDevice == nil || queue == nil)
            return;

        @autoreleasepool
        {
            const auto rowBytes =
                (NSUInteger) levelBytesPerRow(format, plan->width);
            const auto imageBytes = rowBytes * (NSUInteger) plan->height;

            auto ownedStaging = ObjC::Ptr<NSObject<MTLBuffer>> {
                [metalDevice newBufferWithLength:imageBytes * (NSUInteger) plan->depth
                                         options:MTLResourceStorageModeShared]};
            auto staging = (id<MTLBuffer>) ownedStaging.get();

            if (staging == nil)
                return;

            auto commandBuffer = [queue commandBuffer];
            Detail::reportFailureOf(commandBuffer);
            auto blit = [commandBuffer blitCommandEncoder];

            [blit copyFromTexture:source
                             sourceSlice:(NSUInteger) plan->slice
                             sourceLevel:(NSUInteger) plan->level
                            sourceOrigin:MTLOriginMake((NSUInteger) plan->x,
                                                       (NSUInteger) plan->y,
                                                       (NSUInteger) plan->z)
                              sourceSize:MTLSizeMake((NSUInteger) plan->width,
                                                     (NSUInteger) plan->height,
                                                     (NSUInteger) plan->depth)
                                toBuffer:staging
                       destinationOffset:0
                  destinationBytesPerRow:rowBytes
                destinationBytesPerImage:imageBytes];
            [blit endEncoding];

            [commandBuffer commit];
            [commandBuffer waitUntilCompleted];

            auto* out = (unsigned char*) dst;
            const auto* in = (const unsigned char*) [staging contents];

            for (auto image = 0; image < plan->depth; ++image)
                for (auto row = 0; row < plan->height; ++row)
                    std::memcpy(out + (std::size_t) image * (std::size_t) plan->bytesPerImage
                                    + (std::size_t) row * (std::size_t) plan->bytesPerRow,
                                in + (NSUInteger) image * imageBytes
                                    + (NSUInteger) row * rowBytes,
                                (std::size_t) rowBytes);
        }
    }

    id<MTLTexture> subresourceView(int level,
                                   int levelCount,
                                   int slice,
                                   int sliceCount) const
    {
        auto whole = (id<MTLTexture>) texture.get();

        if (whole == nil || level < 0 || levelCount < 1 || slice < 0 || sliceCount < 1
            || level + levelCount > shape.levels)
            return nil;

        const auto slices = shape.isVolume() ? 1 : shape.slices();

        if (shape.isVolume())
        {
            slice = 0;
            sliceCount = 1;
        }

        if (slice + sliceCount > slices)
            return nil;

        if (level == 0 && levelCount == shape.levels && slice == 0
            && sliceCount == slices)
            return whole;

        const auto key = SubresourceViewKey {level, levelCount, slice, sliceCount};

        for (const auto& [cached, view]: views)
            if (cached == key)
                return (id<MTLTexture>) view.get();

        const auto type = shape.isVolume()  ? MTLTextureType3D
                          : sliceCount == 1 ? MTLTextureType2D
                                            : MTLTextureType2DArray;

        auto view = [whole
            newTextureViewWithPixelFormat:whole.pixelFormat
                              textureType:type
                                   levels:NSMakeRange((NSUInteger) level,
                                                      (NSUInteger) levelCount)
                                   slices:NSMakeRange((NSUInteger) slice,
                                                      (NSUInteger) sliceCount)];

        if (view == nil)
            return nil;

        auto owned = ObjC::Ptr<NSObject<MTLTexture>> {};
        owned = (NSObject<MTLTexture>*) view;
        views.add({key, owned});
        return view;
    }

    id<MTLTexture> levelView(int level) const
    {
        auto whole = (id<MTLTexture>) texture.get();

        if (whole == nil || level < 0 || level >= shape.levels)
            return nil;

        if (shape.levels == 1)
            return whole;

        const auto key = SubresourceViewKey {level, 1, 0, levelViewSliceCount};

        for (const auto& [cached, view]: views)
            if (cached == key)
                return (id<MTLTexture>) view.get();

        const auto slices = shape.isVolume() ? 1 : shape.slices();

        auto view = [whole
            newTextureViewWithPixelFormat:whole.pixelFormat
                              textureType:whole.textureType
                                   levels:NSMakeRange((NSUInteger) level, 1)
                                   slices:NSMakeRange(0, (NSUInteger) slices)];

        if (view == nil)
            return nil;

        auto owned = ObjC::Ptr<NSObject<MTLTexture>> {};
        owned = (NSObject<MTLTexture>*) view;
        views.add({key, owned});
        return view;
    }

    id<MTLTexture> depthSliceView(int slice) const
    {
        auto plane = resolvedDepthTexture.get() != nil
                         ? (id<MTLTexture>) resolvedDepthTexture.get()
                         : (id<MTLTexture>) depthTexture.get();

        if (!sampleableDepth || plane == nil || slice < 0
            || slice >= (int) plane.arrayLength * sliceFactor(plane))
            return nil;

        if (plane.textureType == MTLTextureType2D)
            return plane;

        for (const auto& [cached, view]: depthSliceViews)
            if (cached == slice)
                return (id<MTLTexture>) view.get();

        auto view = [plane newTextureViewWithPixelFormat:plane.pixelFormat
                                             textureType:MTLTextureType2D
                                                  levels:NSMakeRange(0, 1)
                                                  slices:NSMakeRange((NSUInteger) slice, 1)];

        if (view == nil)
            return nil;

        auto owned = ObjC::Ptr<NSObject<MTLTexture>> {};
        owned = (NSObject<MTLTexture>*) view;
        depthSliceViews.add({slice, owned});
        return view;
    }

    static int sliceFactor(id<MTLTexture> texture)
    {
        return texture.textureType == MTLTextureTypeCube
                       || texture.textureType == MTLTextureTypeCubeArray
                   ? 6
                   : 1;
    }

    id<MTLTexture> arrayView(int level) const
    {
        if (shape.kind == TextureType::TwoDArray)
            return levelView(level);

        auto whole = (id<MTLTexture>) texture.get();

        if (whole == nil || level < 0 || level >= shape.levels
            || (shape.kind != TextureType::Cube
                && shape.kind != TextureType::CubeArray))
            return nil;

        const auto key = SubresourceViewKey {level, 1, 0, arrayViewSliceCount};

        for (const auto& [cached, view]: views)
            if (cached == key)
                return (id<MTLTexture>) view.get();

        auto view = [whole
            newTextureViewWithPixelFormat:whole.pixelFormat
                              textureType:MTLTextureType2DArray
                                   levels:NSMakeRange((NSUInteger) level, 1)
                                   slices:NSMakeRange(0, (NSUInteger) shape.slices())];

        if (view == nil)
            return nil;

        auto owned = ObjC::Ptr<NSObject<MTLTexture>> {};
        owned = (NSObject<MTLTexture>*) view;
        views.add({key, owned});
        return view;
    }

    Device* device = nullptr;

    int width = 0;
    int height = 0;
    TextureFormat format = TextureFormat::RGBA8Unorm;
    TextureShape shape;
    int levels = 1;
    bool deviceChain = false;
    bool renderTarget = false;
    bool computeWrite = false;
    int samples = 1;
    bool sampleableDepth = false;

    ObjC::Ptr<NSObject<MTLTexture>> texture;
    ObjC::Ptr<NSObject<MTLTexture>> multisampleTexture;
    ObjC::Ptr<NSObject<MTLTexture>> depthTexture;
    ObjC::Ptr<NSObject<MTLTexture>> resolvedDepthTexture;
    CFRef<CVMetalTextureRef> cvTexture;

    mutable Vector<std::pair<SubresourceViewKey, ObjC::Ptr<NSObject<MTLTexture>>>>
        views;

    mutable Vector<std::pair<int, ObjC::Ptr<NSObject<MTLTexture>>>> depthSliceViews;
};

Texture::Texture(Device& device,
                 const TextureDescriptor& descriptor,
                 const void* pixels)
    : impl(device,
           descriptor,
           pixels,
           pixels != nullptr ? InitialData::Pixels : InitialData::None)
{
}

Texture::Texture(Device& device,
                 const TextureDescriptor& descriptor,
                 std::span<const TextureSubresource> subresources)
    : impl(device, descriptor, nullptr, InitialData::Subresources)
{
    if (!isValid())
        return;

    const auto plan = planSubresourceUploads(impl->shape, impl->format, subresources);

    if (!plan.valid)
    {
        impl->texture.release();
        return;
    }

    impl->upload(plan.uploads);
}

Texture::Texture(Device& device, void* nativePixelBuffer)
    : impl(device, nativePixelBuffer)
{
}

void Texture::update(const void* pixels, int bytesPerRow)
{
    if (bytesPerRow < 0)
        return;

    impl->update(pixels, bytesPerRow);
}

void Texture::update(const Graphics::Rect& region,
                     const void* pixels,
                     int bytesPerRow)
{
    if (bytesPerRow < 0)
        return;

    impl->updateRegion((int) std::lround(region.x),
                       (int) std::lround(region.y),
                       (int) std::lround(region.w),
                       (int) std::lround(region.h),
                       pixels,
                       bytesPerRow);
}

void Texture::updateSubresource(const TextureRegion& region, const void* pixels)
{
    impl->update(region, pixels);
}

void Texture::read(void* dst, int bytesPerRow) const
{
    if (bytesPerRow < 0)
        return;

    impl->readRegion(0, 0, impl->width, impl->height, dst, bytesPerRow);
}

void Texture::read(const Graphics::Rect& region, void* dst, int bytesPerRow) const
{
    if (bytesPerRow < 0)
        return;

    impl->readRegion((int) std::lround(region.x),
                     (int) std::lround(region.y),
                     (int) std::lround(region.w),
                     (int) std::lround(region.h),
                     dst,
                     bytesPerRow);
}

void Texture::readSubresource(const TextureRegion& region, void* dst) const
{
    impl->read(region, dst);
}

TextureType Texture::kind() const
{
    return impl->shape.kind;
}

int Texture::arrayLength() const
{
    return impl->shape.layers;
}

int Texture::volumeDepth() const
{
    return impl->shape.depth;
}

int Texture::slices() const
{
    return impl->shape.slices();
}

void* Texture::nativeSubresourceView(int level,
                                     int levelCount,
                                     int slice,
                                     int sliceCount) const
{
    return (__bridge void*) impl->subresourceView(level, levelCount, slice, sliceCount);
}

void* Texture::nativeLevelView(int level) const
{
    return (__bridge void*) impl->levelView(level);
}

void* Texture::nativeArrayView(int level) const
{
    return (__bridge void*) impl->arrayView(level);
}

void* Texture::nativeDepthSliceView(int slice) const
{
    return (__bridge void*) impl->depthSliceView(slice);
}

int Texture::width() const
{
    return impl->width;
}

int Texture::height() const
{
    return impl->height;
}

TextureFormat Texture::format() const
{
    return impl->format;
}

bool Texture::isValid() const
{
    return impl->texture.get() != nil;
}

bool Texture::isRenderTarget() const
{
    return impl->renderTarget && impl->texture.get() != nil;
}

bool Texture::isCube() const
{
    return impl->shape.kind == TextureType::Cube && impl->texture.get() != nil;
}

int Texture::mipLevels() const
{
    return impl->levels;
}

bool Texture::isComputeWritable() const
{
    return impl->computeWrite && impl->texture.get() != nil;
}

bool Texture::hasDepth() const
{
    return impl->depthTexture.get() != nil;
}

bool Texture::hasStencil() const
{
    auto depth = (id<MTLTexture>) impl->depthTexture.get();

    return depth != nil
           && depth.pixelFormat == MTLPixelFormatDepth32Float_Stencil8;
}

bool Texture::hasSampleableDepth() const
{
    return impl->sampleableDepth && impl->depthTexture.get() != nil;
}

int Texture::sampleCount() const
{
    return impl->samples;
}

void* Texture::nativeTexture() const
{
    return (__bridge void*) impl->texture.get();
}

void* Texture::nativeDepthTexture() const
{
    return (__bridge void*) impl->depthTexture.get();
}

void* Texture::nativeMultisampleTexture() const
{
    return (__bridge void*) impl->multisampleTexture.get();
}

void* Texture::nativeResolvedDepthTexture() const
{
    return (__bridge void*) impl->resolvedDepthTexture.get();
}

void* Texture::nativeReadView() const
{
    return nullptr;
}
} // namespace eacp::GPU
