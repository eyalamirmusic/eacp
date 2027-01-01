#include "ImageCache.h"

#include <eacp/GPU/Texture/MipChain.h>

namespace eacp::UI
{
std::uint64_t ImageCache::hashFor(const eacp::Graphics::Image& image)
{
    auto buffer = image.pixelBuffer();
    auto generation = image.pixelGeneration();
    auto& entry = known[buffer.lock().get()];

    auto sameBuffer =
        !entry.buffer.owner_before(buffer) && !buffer.owner_before(entry.buffer);

    if (!entry.buffer.expired() && sameBuffer && entry.generation == generation)
        return entry.hash;

    entry.buffer = buffer;
    entry.generation = generation;
    entry.hash = contentHashOf(image);
    return entry.hash;
}

ImageRef ImageCache::get(const eacp::Graphics::Image& image)
{
    if (!image.isValid())
        return nullptr;

    auto hash = hashFor(image);

    if (auto found = entries.find(hash); found != entries.end())
        return found->second;

    return upload(image,
                  hash,
                  GPU::buildPictureMipLevels(
                      image.pixels().data(), image.width(), image.height()));
}

ImageRef ImageCache::get(const PreparedImage& prepared)
{
    if (!prepared.isValid())
        return nullptr;

    const auto& image = prepared.getImage();
    auto hash = prepared.getHash();

    known[image.pixelBuffer().lock().get()] = {
        image.pixelBuffer(), image.pixelGeneration(), hash};

    if (auto found = entries.find(hash); found != entries.end())
        return found->second;

    return upload(image, hash, prepared.getLevelsBelow());
}

ImageRef ImageCache::upload(const eacp::Graphics::Image& image,
                            std::uint64_t hash,
                            const MipLevels& levelsBelow)
{
    auto levels = Vector<GPU::TextureSubresource> {};
    levels.add({.level = 0, .pixels = image.pixels().data()});

    for (const auto& below: levelsBelow)
        levels.add({.level = levels.size(), .pixels = below.data()});

    auto descriptor = GPU::TextureDescriptor {};
    descriptor.width = image.width();
    descriptor.height = image.height();
    descriptor.format = GPU::TextureFormat::RGBA8Unorm;
    descriptor.mipLevels = levels.size();

    auto entry = std::make_shared<ImageTexture>(
        descriptor,
        std::span<const GPU::TextureSubresource> {levels.data(),
                                                  (std::size_t) levels.size()},
        hash);

    if (!entry->texture.isValid())
        return nullptr;

    entries.emplace(hash, entry);

    return entry;
}

void ImageCache::clear()
{
    entries.clear();
    known.clear();
}

void ImageCache::releaseUnused()
{
    for (auto it = entries.begin(); it != entries.end();)
    {
        if (it->second.use_count() == 1)
            it = entries.erase(it);
        else
            ++it;
    }

    for (auto it = known.begin(); it != known.end();)
    {
        if (it->second.buffer.expired() || !entries.contains(it->second.hash))
            it = known.erase(it);
        else
            ++it;
    }
}

int ImageCache::size() const
{
    return (int) entries.size();
}
} // namespace eacp::UI
