#pragma once

#include "ImageTexture.h"
#include "PreparedImage.h"

#include <unordered_map>

namespace eacp::UI
{
// One texture per distinct pixel content, keyed by a 64-bit hash of the pixels.
// A texture lives while a caller holds its ImageRef, until releaseUnused().
class ImageCache
{
public:
    // Uploaded with its mip chain on first ask. Null for an empty image or one
    // larger than the device allows. Hashes every pixel once per buffer write and
    // builds the chain on the calling thread; a PreparedImage did both already.
    ImageRef get(const eacp::Graphics::Image& image);

    // The same texture as get(prepared.getImage()), only uploading.
    ImageRef get(const PreparedImage& prepared);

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
    ImageRef upload(const eacp::Graphics::Image& image,
                    std::uint64_t hash,
                    const MipLevels& levelsBelow);

    std::unordered_map<std::uint64_t, ImageRef> entries;
    std::unordered_map<const void*, PixelBufferHash> known;
};
} // namespace eacp::UI
