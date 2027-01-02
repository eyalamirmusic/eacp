#include "PreparedImage.h"

#include <eacp/Core/Utils/Hash.h>
#include <eacp/GPU/Texture/MipChain.h>

namespace eacp::UI
{
std::uint64_t contentHashOf(const eacp::Graphics::Image& image)
{
    const auto size =
        (std::uint64_t) image.width() << 32 | (std::uint32_t) image.height();
    const auto& pixels = image.pixels();

    return Hashing::xxh64({pixels.data(), (std::size_t) pixels.size()}, size);
}

PreparedImage::PreparedImage(const eacp::Graphics::Image& imageToPrepare)
{
    if (!imageToPrepare.isValid())
        return;

    image = imageToPrepare;
    hash = contentHashOf(image);
    levelsBelow = std::make_shared<const MipLevels>(GPU::buildPictureMipLevels(
        image.pixels().data(), image.width(), image.height()));
}

bool PreparedImage::isValid() const
{
    return levelsBelow != nullptr;
}

const eacp::Graphics::Image& PreparedImage::getImage() const
{
    return image;
}

std::uint64_t PreparedImage::getHash() const
{
    return hash;
}

const MipLevels& PreparedImage::getLevelsBelow() const
{
    static const auto none = MipLevels {};

    return levelsBelow != nullptr ? *levelsBelow : none;
}
} // namespace eacp::UI
