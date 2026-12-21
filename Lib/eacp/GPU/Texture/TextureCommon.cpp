#include "Texture.h"

#include "TextureShape.h"

namespace eacp::GPU
{
void Texture::update(const Graphics::Rect& region,
                     const void* pixels,
                     int bytesPerRow)
{
    if (bytesPerRow < 0)
        return;

    const auto levelZero =
        levelZeroRegion(kind(), format(), roundToTexels(region), bytesPerRow);

    if (levelZero)
        updateSubresource(*levelZero, pixels);
}

void Texture::read(void* dst, int bytesPerRow) const
{
    if (bytesPerRow < 0)
        return;

    const auto whole = TexelRect {0, 0, width(), height()};

    if (const auto levelZero = levelZeroRegion(kind(), format(), whole, bytesPerRow))
        readSubresource(*levelZero, dst);
}

void Texture::read(const Graphics::Rect& region, void* dst, int bytesPerRow) const
{
    if (bytesPerRow < 0)
        return;

    const auto levelZero =
        levelZeroRegion(kind(), format(), roundToTexels(region), bytesPerRow);

    if (levelZero)
        readSubresource(*levelZero, dst);
}

bool Texture::isCube() const
{
    return isValid() && kind() == TextureType::Cube;
}
} // namespace eacp::GPU
