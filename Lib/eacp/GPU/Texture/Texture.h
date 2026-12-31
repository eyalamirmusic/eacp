#pragma once

#include "../CommandBuffer/Copy.h"
#include "../Common.h"

#include <cstddef>
#include <span>

namespace eacp::GPU
{
class Device;

// What each format is for and what it cannot do: README.md, "Texture formats".
enum class TextureFormat
{
    RGBA8Unorm,
    BGRA8Unorm,
    R8Unorm,
    RG8Unorm,

    // Filtering a 32-bit float format is not guaranteed: sample it Nearest.
    RGBA16Float,
    RGBA32Float,
    R32Float,
    R16Float,
    RG16Float,
    RG32Float,
    R16Unorm,

    // Read with read(), Load or texelFetch, never filtered; one mip level.
    R32Uint,

    // read() and update() move the encoded bytes; no kernel can write one.
    RGBA8UnormSrgb,
    BGRA8UnormSrgb,

    RG16Unorm,
    RGBA16Unorm,

    // Packed into one little-endian 32-bit word, red in the lowest bits.
    RGB10A2Unorm,
    RG11B10Float,

    // Sampled only: neither a renderTarget nor a computeWrite texture.
    RGB9E5Float,

    // Read with read(), Load or texelFetch, never filtered, blended or mipmapped.
    R8Uint,
    RG8Uint,
    RGBA8Uint,
    R16Uint,
    RG16Uint,
    RGBA16Uint,
    RG32Uint,
    RGBA32Uint,
    R8Sint,
    RG8Sint,
    RGBA8Sint,
    R16Sint,
    RG16Sint,
    RGBA16Sint,
    R32Sint,
    RG32Sint,
    RGBA32Sint,

    // Uploaded as compressed blocks, never encoded or decoded by eacp. Needs
    // Device::supportsBlockCompression; a chain comes only through mipLevels.
    BC1RGBA,
    BC2RGBA,
    BC3RGBA,
    BC7RGBA,
    BC1RGBASrgb,
    BC2RGBASrgb,
    BC3RGBASrgb,
    BC7RGBASrgb,
    BC4RUnorm,
    BC4RSnorm,
    BC5RGUnorm,
    BC5RGSnorm,
    BC6HRGBUfloat
};

enum class TextureFormatKind
{
    Unorm,
    Snorm,
    Float,
    Uint,
    Sint
};

// texelBytes is 0 on a block-compressed format, blockBytes 0 on every other.
struct TextureFormatTraits
{
    int texelBytes = 0;
    int blockBytes = 0;
    int channels = 0;
    TextureFormatKind kind = TextureFormatKind::Unorm;
    bool srgb = false;
};

TextureFormatTraits textureFormatTraits(TextureFormat format);

// Whether one record of this format covers a 4x4 block of texels.
bool isCompressedFormat(TextureFormat format);

// Every format but the block-compressed ones and RGB9E5Float.
bool isRenderableFormat(TextureFormat format);

// 0 for a format that has no blocks. A level smaller than 4x4 is one block.
int bytesPerBlock(TextureFormat format);

// 0 for a block-compressed format; levelBytesPerRow covers both.
int bytesPerPixel(TextureFormat format);

int formatChannels(TextureFormat format);

// Tightly packed; in rows of 4x4 blocks on a compressed format.
int levelBytesPerRow(TextureFormat format, int width);

int levelRows(TextureFormat format, int height);

// One level of one slice, tightly packed.
int levelBytes(TextureFormat format, int width, int height);

// Whether [origin, origin + extent) is a non-empty range inside [0, limit).
bool isWithin(int origin, int extent, int limit);

bool isFloatFormat(TextureFormat format);

bool isIntegerFormat(TextureFormat format);

bool isUnsignedIntegerFormat(TextureFormat format);

bool isSignedIntegerFormat(TextureFormat format);

bool isSrgbFormat(TextureFormat format);

// The format itself when it has no sRGB (or linear) twin.
TextureFormat srgbFormatFor(TextureFormat format);

TextureFormat linearFormatFor(TextureFormat format);

// Whether a kernel may write this format on every device eacp runs on.
// Device::supportsComputeWrite answers for one device.
bool supportsComputeWrite(TextureFormat format);

enum class TextureFilter
{
    Linear,
    Nearest
};

enum class TextureAddressMode
{
    Clamp,
    Repeat
};

// LessEqual reads 1 where `reference <= texel`, through sampleCompare.
enum class TextureCompare
{
    None,
    LessEqual
};

// Declared by the shader for one texture slot and fixed when it compiles; a
// shader that picks its sampler per draw binds a Sampler (Sampler.h).
struct TextureSampling
{
    TextureFilter filter = TextureFilter::Nearest;
    TextureAddressMode addressMode = TextureAddressMode::Clamp;
    TextureCompare compare = TextureCompare::None;
};

constexpr int samplingConfigurations = 8;

int samplingIndex(const TextureSampling& sampling);

TextureSampling samplingConfiguration(int index);

// A cube's slice is layer * 6 + face, faces in +X, -X, +Y, -Y, +Z, -Z order. A
// volume has one slice and addresses its images by z.
enum class TextureType
{
    TwoD,
    Cube,
    TwoDArray,
    CubeArray,
    ThreeD
};

// Sampling state comes from the shader (TextureSampling), not from here.
struct TextureDescriptor
{
    int width = 0;
    int height = 0;
    TextureFormat format = TextureFormat::RGBA8Unorm;

    // Lets Frame::beginPass(texture) render into it. Created with null pixels;
    // only an isRenderableFormat format.
    bool renderTarget = false;

    // The clear colour a pass is expected to use: a fast-clear hint on D3D12,
    // ignored elsewhere and without renderTarget.
    Graphics::Color clearColor = Graphics::Color::black();

    // Lets a kernel write it. Only a format Device::supportsComputeWrite allows;
    // update() still works.
    bool computeWrite = false;

    // Builds the chain down to 1x1 on the CPU from the pixels passed in. update()
    // rebuilds it, update(region, ...) does not; one level on a compressed or
    // integer format. Frame::generateMipmaps builds it on the GPU.
    bool mipmapped = false;

    // With `mipmapped`, builds the chain on the GPU from level 0. Metal only, for
    // RGBA8Unorm, BGRA8Unorm, R8Unorm, RG8Unorm and RGBA16Float; the CPU elsewhere.
    bool mipmapsOnDevice = false;

    // Levels the caller supplies, 0 for one level (or `mipmapped`'s chain).
    // `pixels` holds them tightly packed, level 0 first, each slice's chain in
    // turn; a volume's are level-major. Null pixels only on a renderTarget or
    // computeWrite texture. Invalid with `mipmapped`, above mipLevelCount, and
    // with a nonzero update() bytesPerRow.
    int mipLevels = 0;

    // A depth buffer for passes into this target, living as long as it. Ignored
    // without renderTarget.
    bool depth = false;

    // Lets a later pass sample the depth buffer (RenderPass::setFragmentDepthTexture),
    // after the pass that wrote it with DepthAction::Keep. Implies depth.
    bool sampleableDepth = false;

    // A stencil plane in the depth buffer. Implies depth.
    bool stencil = false;

    // The depth and stencil a pass is expected to clear to: a fast-clear hint on
    // D3D12, ignored elsewhere.
    float clearDepth = 1.f;
    unsigned char clearStencil = 0;

    // Above 1, passes render into a multisampled companion resolved into this
    // texture at the end of every pass. Pipelines must use the same sampleCount.
    int sampleCount = 1;

    // The same as kind = TextureType::Cube. Six square faces as one block in
    // +X, -X, +Y, -Y, +Z, -Z order, row 0 at the top. Never multisampled.
    bool cube = false;

    // Invalid: a multisampled kind but TwoD; a compressed ThreeD, or one with
    // depth, stencil or sampleableDepth; a CubeArray without
    // Device::supportsCubeArrays().
    TextureType kind = TextureType::TwoD;

    // Layers of a TwoDArray or cubes of a CubeArray, up to
    // Device::maxTextureLayers().
    int arrayLength = 1;

    // Images of a ThreeD texture, up to Device::maxTextureSize3D().
    int volumeDepth = 1;
};

// A size of 0 runs from the origin to the edge of the level. bytesPerRow 0 is
// tightly packed (rows of blocks on a compressed format); bytesPerImage 0 is
// bytesPerRow times the rows. A compressed region lies on the block grid.
struct TextureRegion
{
    int level = 0;
    int slice = 0;
    TextureOrigin origin;
    TextureExtent size = {0, 0, 0};
    int bytesPerRow = 0;
    int bytesPerImage = 0;

    static TextureRegion wholeLevel(int level, int slice = 0);
};

// Strides as in TextureRegion. Subresources not named are left unwritten.
struct TextureSubresource
{
    int level = 0;
    int slice = 0;
    const void* pixels = nullptr;
    int bytesPerRow = 0;
    int bytesPerImage = 0;
};

// Created from tightly packed pixels (levelBytes per level and slice), row 0 at
// the top, or null pixels for an uninitialised texture.
class Texture
{
public:
    Texture(Device& device, const TextureDescriptor& descriptor, const void* pixels);

    // With `mipmapped` and only level 0 named per slice, eacp builds each chain.
    Texture(Device& device,
            const TextureDescriptor& descriptor,
            std::span<const TextureSubresource> subresources);

    // Wraps a CVPixelBuffer without copying; see Device::wrapPixelBuffer for its
    // lifetime. Invalid off Apple platforms.
    Texture(Device& device, void* nativePixelBuffer);

    int width() const;
    int height() const;
    TextureFormat format() const;

    bool isValid() const;

    bool isCube() const;

    TextureType kind() const;

    int arrayLength() const;

    int volumeDepth() const;

    // arrayLength() times six on a cube kind, arrayLength() on a TwoDArray, 1
    // otherwise.
    int slices() const;

    bool isRenderTarget() const;

    bool isComputeWritable() const;

    int mipLevels() const;

    bool hasDepth() const;

    bool hasStencil() const;

    int sampleCount() const;

    bool hasSampleableDepth() const;

    // Re-uploads every slice in the creation layout, reusing the resource.
    // bytesPerRow 0 is tightly packed and must be 0 on a compressed or
    // mipLevels texture. A no-op on a wrapped or invalid texture, null pixels or
    // a negative bytesPerRow.
    void update(const void* pixels, int bytesPerRow = 0);

    // region is in texels from the top-left; pixels' rows are the region's
    // width unless bytesPerRow is larger. A no-op unless the region is non-empty
    // and inside the texture, and on any kind but TwoD or a compressed format.
    void update(const Graphics::Rect& region,
                const void* pixels,
                int bytesPerRow = 0);

    // Blocks until the GPU copy completes. Sees only committed work: call
    // Frame::flush() first inside the frame that drew it. Layout and no-ops as
    // update().
    void read(void* dst, int bytesPerRow = 0) const;
    void read(const Graphics::Rect& region, void* dst, int bytesPerRow = 0) const;

    // A no-op when the region leaves the level, names a missing level or slice,
    // or is off the block grid; readSubresource also on a compressed texture. A
    // chain eacp built is not rebuilt.
    void updateSubresource(const TextureRegion& region, const void* pixels);
    void readSubresource(const TextureRegion& region, void* dst) const;

    void* nativeTexture() const;

    // The SRV on D3D12; null on Metal.
    void* nativeReadView() const;

    // An MTLTexture on Metal, null without depth and on D3D12.
    void* nativeDepthTexture() const;

    // The multisampled companion; null on a single-sampled target and on D3D12.
    void* nativeMultisampleTexture() const;

    // Null unless multisampled with sampleableDepth, and on D3D12.
    void* nativeResolvedDepthTexture() const;

    // The views below are MTLTextures kept for the texture's life; null on D3D12
    // and Vulkan, and for a range the texture lacks.
    void* nativeSubresourceView(int level,
                                int levelCount,
                                int slice,
                                int sliceCount) const;

    void* nativeLevelView(int level) const;

    // Null on a TwoD or ThreeD texture.
    void* nativeArrayView(int level) const;

    // Null without sampleableDepth.
    void* nativeDepthSliceView(int slice) const;

private:
    friend class SharedTexture;

    struct SharedMemory
    {
        void* handle = nullptr;
    };

    // Defined only where SharedTexture::isSupported().
    Texture(Device& device, SharedMemory bgraRenderTarget);

    struct Native;
    Pimpl<Native> impl;
};
} // namespace eacp::GPU
