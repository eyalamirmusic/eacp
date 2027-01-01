#pragma once

#include "../Common.h"

#include <eacp/GPU/Texture/Texture.h>

#include <cstdint>
#include <memory>
#include <span>

namespace eacp::UI
{
// Made only by ImageCache; shared by every recording that draws it.
struct ImageTexture
{
    ImageTexture(const GPU::TextureDescriptor& descriptor,
                 const void* pixels,
                 std::uint64_t hashToUse);

    // Every level, from level 0.
    ImageTexture(const GPU::TextureDescriptor& descriptor,
                 std::span<const GPU::TextureSubresource> levels,
                 std::uint64_t hashToUse);

    GPU::Texture texture;
    int width = 0;
    int height = 0;
    // Of the pixels.
    std::uint64_t hash = 0;
};

using ImageRef = std::shared_ptr<const ImageTexture>;
} // namespace eacp::UI
