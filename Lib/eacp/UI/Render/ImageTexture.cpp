#include "ImageTexture.h"

#include <eacp/GPU/Device/Device.h>

namespace eacp::UI
{
ImageTexture::ImageTexture(const GPU::TextureDescriptor& descriptor,
                           const void* pixels,
                           std::uint64_t hashToUse)
    : texture(GPU::Device::shared(), descriptor, pixels)
    , width(descriptor.width)
    , height(descriptor.height)
    , hash(hashToUse)
{
}

ImageTexture::ImageTexture(const GPU::TextureDescriptor& descriptor,
                           std::span<const GPU::TextureSubresource> levels,
                           std::uint64_t hashToUse)
    : texture(GPU::Device::shared(), descriptor, levels)
    , width(descriptor.width)
    , height(descriptor.height)
    , hash(hashToUse)
{
}
} // namespace eacp::UI
