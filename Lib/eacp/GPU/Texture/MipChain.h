#pragma once

#include "Texture.h"

#include <eacp/Core/Utils/Containers.h>

#include <cstdint>

namespace eacp::GPU
{
// Counting level 0, down to 1x1: a 64x16 texture has 7.
int mipLevelCount(int width, int height);

// Never below 1.
int mipExtent(int extent, int level);

// Tightly packed, level 0 first: the layout TextureDescriptor::mipLevels takes.
int mipChainBytes(TextureFormat format, int width, int height, int levels);

// False for block-compressed and integer formats.
bool canBuildMipChain(TextureFormat format);

// Every level of a texture, tightly packed, level 0 first (a copy of the
// source).
struct MipChain
{
    bool isValid() const;
    int levelCount() const;

    const void* level(int index) const;

    Vector<Vector<std::uint8_t>> levels;
};

// Averages 2x2 blocks, sRGB colour channels in linear light. bytesPerRow as in
// Texture::update. Empty for a format canBuildMipChain refuses.
MipChain buildMipChain(const void* pixels,
                       int width,
                       int height,
                       TextureFormat format,
                       int bytesPerRow = 0);

// Levels 1 and below of tightly packed RGBA8 pixels, as mipmapsOnDevice filters
// them to within a few steps: buildMipChain's at an even extent, resampled
// bilinearly at an odd one, where buildMipChain drops the last row or column.
Vector<Vector<std::uint8_t>>
    buildPictureMipLevels(const std::uint8_t* pixels, int width, int height);
} // namespace eacp::GPU
