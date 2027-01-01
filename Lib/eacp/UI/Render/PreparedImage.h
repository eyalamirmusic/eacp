#pragma once

#include "../Common.h"

#include <eacp/Graphics/Image/Image.h>

#include <cstdint>
#include <memory>

namespace eacp::UI
{
using MipLevels = Vector<Vector<std::uint8_t>>;

// Of the size and the pixels.
std::uint64_t contentHashOf(const eacp::Graphics::Image& image);

// An image with its content hash and the mip levels below it, so that
// ImageCache::get only uploads it. Make one on any thread. Copies share
// everything; drop them after the upload to free the pixels and levels.
class PreparedImage
{
public:
    PreparedImage() = default;
    explicit PreparedImage(const eacp::Graphics::Image& imageToPrepare);

    // False for an empty image.
    bool isValid() const;

    const eacp::Graphics::Image& getImage() const;
    std::uint64_t getHash() const;

    // Level 1 first.
    const MipLevels& getLevelsBelow() const;

private:
    eacp::Graphics::Image image;
    std::uint64_t hash = 0;
    std::shared_ptr<const MipLevels> levelsBelow;
};
} // namespace eacp::UI
