#include "ImageCache.h"

#include "ContentHash.h"

#include <cstring>

namespace eacp::UI
{
namespace
{
std::uint64_t hashOf(const eacp::Graphics::Image& image)
{
    auto hash = ContentHash {};
    hash.mix(image.width());
    hash.mix(image.height());

    const auto* bytes = image.pixels().data();
    auto words = image.pixels().size() / 4;

    for (auto i = 0; i < words; ++i)
    {
        auto word = std::uint32_t {};
        std::memcpy(&word, bytes + i * 4, sizeof(word));
        hash.mix(word);
    }

    return hash.get();
}
} // namespace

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
    entry.hash = hashOf(image);
    return entry.hash;
}

ImageRef ImageCache::get(const eacp::Graphics::Image& image)
{
    if (!image.isValid() || image.width() <= 0 || image.height() <= 0)
        return nullptr;

    auto hash = hashFor(image);
    auto found = entries.find(hash);

    if (found != entries.end())
        return found->second;

    auto descriptor = GPU::TextureDescriptor {};
    descriptor.width = image.width();
    descriptor.height = image.height();
    descriptor.format = GPU::TextureFormat::RGBA8Unorm;
    descriptor.mipmapped = true;
    descriptor.mipmapsOnDevice = true;

    auto entry =
        std::make_shared<ImageTexture>(descriptor, image.pixels().data(), hash);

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
