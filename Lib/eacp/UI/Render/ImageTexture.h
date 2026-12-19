#pragma once

#include "../Common.h"

#include <eacp/GPU/Texture/Texture.h>

#include <cstdint>
#include <memory>

namespace eacp::UI
{
// Made only by ImageCache; shared by every recording that draws it.
struct ImageTexture
{
    ImageTexture(const GPU::TextureDescriptor& descriptor,
                 const void* pixels,
                 std::uint64_t hashToUse);

    GPU::Texture texture;
    int width = 0;
    int height = 0;
    // Of the pixels.
    std::uint64_t hash = 0;
};

using ImageRef = std::shared_ptr<const ImageTexture>;
} // namespace eacp::UI
