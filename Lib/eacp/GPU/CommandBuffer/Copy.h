#pragma once

#include <cstdint>

namespace eacp::GPU
{
// z picks a volume's image; 0 on every other kind.
struct TextureOrigin
{
    int x = 0;
    int y = 0;
    int z = 0;
};

// 0 runs to the edge of the source level. depth is 1 except on a volume.
struct TextureExtent
{
    int width = 0;
    int height = 0;
    int depth = 1;
};

// A cube face is a slice (+X, -X, +Y, -Y, +Z, -Z), a cube array's is
// layer * 6 + face. A volume has one slice and copies to and from volumes only.
struct TextureCopyRegion
{
    int sourceLevel = 0;
    int sourceSlice = 0;
    TextureOrigin sourceOrigin;

    int destinationLevel = 0;
    int destinationSlice = 0;
    TextureOrigin destinationOrigin;

    TextureExtent size;

    int sliceCount = 1;

    static TextureCopyRegion wholeLevel(int level, int slice = 0);
};

// bytesPerRow and bytesPerImage of 0 mean tightly packed. bufferOffset is a
// multiple of four and of the texel size; bytesPerRow of the texel size.
struct BufferTextureCopy
{
    std::int64_t bufferOffset = 0;
    int bytesPerRow = 0;

    int level = 0;
    int slice = 0;
    TextureOrigin origin;
    TextureExtent size;

    int bytesPerImage = 0;
};
} // namespace eacp::GPU
