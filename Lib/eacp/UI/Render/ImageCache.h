#pragma once

#include "ImageTexture.h"

#include <eacp/Graphics/Image/Image.h>

#include <unordered_map>

namespace eacp::UI
{
// One texture per distinct pixel content, keyed by a 64-bit hash of the pixels.
// A texture lives while a caller holds its ImageRef, until releaseUnused().
class ImageCache
{
public:
    // Uploaded with its mip chain on first ask. Null for an empty image or one
    // larger than the device allows. Hashes every pixel once per buffer write.
    ImageRef get(const eacp::Graphics::Image& image);

    // Drops textures only the cache holds.
    void releaseUnused();

    // For a replaced device; references already handed out keep the old
    // textures.
    void clear();

    int size() const;

private:
    struct PixelBufferHash
    {
        std::weak_ptr<const void> buffer;
        std::uint64_t generation = 0;
        std::uint64_t hash = 0;
    };

    std::uint64_t hashFor(const eacp::Graphics::Image& image);

    std::unordered_map<std::uint64_t, ImageRef> entries;
    std::unordered_map<const void*, PixelBufferHash> known;
};
} // namespace eacp::UI
