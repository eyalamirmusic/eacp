#include "CoverageAtlas.h"

#include <eacp/GPUWidgets/Path/CoverageKernel.h>

#include <algorithm>

namespace eacp::UI
{
namespace
{
constexpr auto opaqueSize = 4;

constexpr auto initialSize = 64;
constexpr auto maximumSize = 4096;

constexpr auto quietWalksDoublingCap = 16;

constexpr auto shelfRounding = 8;

int shelfHeightFor(int height)
{
    return (height + shelfRounding - 1) / shelfRounding * shelfRounding;
}

bool shelfSuits(int shelfHeight, int height)
{
    return height <= shelfHeight
           && shelfHeight - height < std::max(shelfRounding, height / 4);
}

bool fitsEmptyShelf(int width, int height, int size)
{
    if (width <= size - opaqueSize && height <= size)
        return true;

    return width <= size && height <= size - opaqueSize;
}

GPU::TextureDescriptor describeAtlas(int size)
{
    auto descriptor = GPU::TextureDescriptor {};
    descriptor.width = size;
    descriptor.height = size;
    descriptor.format = GPUWidgets::coverageFormat();
    descriptor.computeWrite = true;
    return descriptor;
}
} // namespace

CoverageAtlas::CoverageAtlas()
{
    setQuietWalksToShrink(defaultQuietWalksToShrink);
    resizeTo(initialSize);
}

void CoverageAtlas::setQuietWalksToShrink(int walks)
{
    quietWalksNeeded = std::max(1, walks);
    maximumQuietWalks = quietWalksNeeded * quietWalksDoublingCap;
}

int CoverageAtlas::getWidth() const
{
    return texture->width();
}

int CoverageAtlas::getHeight() const
{
    return texture->height();
}

void CoverageAtlas::repackAt(int size)
{
    if (size == texture->width())
        reset();
    else
        resizeTo(size);

    ++atlasGeneration;
}

void CoverageAtlas::resizeTo(int size)
{
    auto descriptor = describeAtlas(size);
    format = descriptor.format;
    texture.emplace(GPU::Device::shared(), descriptor, nullptr);

    seedOpaqueTexel();
    reset();
}

void CoverageAtlas::seedOpaqueTexel()
{
    constexpr auto widestTexelBytes = 4;
    std::uint8_t white[opaqueSize * opaqueSize * widestTexelBytes];
    std::fill(std::begin(white), std::end(white), (std::uint8_t) 255);

    texture->update({0.f, 0.f, (float) opaqueSize, (float) opaqueSize}, white);
}

void CoverageAtlas::reset()
{
    shelves.clear();
    shelves.add({0, opaqueSize, opaqueSize, true});
    usedTexels = opaqueSize * opaqueSize;
    releasedTexels = 0;
    widestSlot = 0;
    tallestSlot = 0;
}

float CoverageAtlas::getFillFraction() const
{
    auto extent = (std::int64_t) texture->width();

    return (float) ((double) usedTexels / (double) (extent * extent));
}

Rect CoverageAtlas::getOpaqueUV() const
{
    auto centre = (float) (opaqueSize / 2) + 0.5f;
    auto size = (float) texture->width();

    return {centre / size, centre / size, 0.f, 0.f};
}

bool CoverageAtlas::takeMovedFlag()
{
    auto result = moved;
    moved = false;
    return result;
}

Rect CoverageAtlas::uvFor(int x, int y, int width, int height) const
{
    auto extent = (float) texture->width();

    return {(float) x / extent,
            (float) y / extent,
            (float) width / extent,
            (float) height / extent};
}

bool CoverageAtlas::isShelfEmpty() const
{
    return shelves.size() == 1 && shelves[0].empty;
}

CoverageAtlas::Shelf* CoverageAtlas::findShelf(int width, int height)
{
    auto size = texture->width();
    auto* best = (Shelf*) nullptr;

    for (auto& shelf: shelves)
        if (shelf.x + width <= size && shelfSuits(shelf.height, height)
            && (best == nullptr || shelf.height < best->height))
            best = &shelf;

    if (best != nullptr)
        return best;

    auto& last = shelves.back();

    if (last.empty && last.x + width <= size && last.y + height <= size)
    {
        last.height =
            std::max(last.height, std::min(shelfHeightFor(height), size - last.y));
        return &last;
    }

    auto below = last.y + last.height;

    if (width <= size && below + height <= size)
    {
        shelves.add(
            {below, std::min(shelfHeightFor(height), size - below), 0, true});
        return &shelves.back();
    }

    for (auto& shelf: shelves)
        if (shelf.x + width <= size && height <= shelf.height
            && (best == nullptr || shelf.height < best->height))
            best = &shelf;

    return best;
}

std::optional<CoverageAtlas::Slot> CoverageAtlas::placeOnShelf(int width, int height)
{
    auto size = texture->width();

    if (width > size || height > size)
        return {};

    auto* shelf = findShelf(width, height);

    if (shelf == nullptr)
        return {};

    auto slot = Slot {};
    slot.x = shelf->x;
    slot.y = shelf->y;
    slot.width = width;
    slot.height = height;
    slot.uv = uvFor(slot.x, slot.y, width, height);

    shelf->x += width;
    shelf->empty = false;
    usedTexels += (std::int64_t) width * height;
    widestSlot = std::max(widestSlot, width);
    tallestSlot = std::max(tallestSlot, height);

    return slot;
}

bool CoverageAtlas::makeRoomFor(int width, int height)
{
    if (!relocationAllowed)
        return false;

    if (!fitsEmptyShelf(width, height, maximumSize))
        return false;

    if (shouldCompactFor(width, height))
    {
        repackAt(texture->width());
        moved = true;
        compactedThisWalk = true;
        return true;
    }

    auto size = texture->width();

    if (size >= maximumSize)
        return false;

    auto grown = size * 2;

    while (grown < maximumSize && !fitsEmptyShelf(width, height, grown))
        grown *= 2;

    repackAt(grown);
    moved = true;

    if (walksSinceShrink < quietWalksNeeded)
        quietWalksNeeded = std::min(quietWalksNeeded * 2, maximumQuietWalks);

    walksSinceGrow = 0;
    return true;
}

bool CoverageAtlas::shouldCompactFor(int width, int height) const
{
    auto size = texture->width();

    if (isShelfEmpty() || compactionReplayed || !fitsEmptyShelf(width, height, size))
        return false;

    if (size >= maximumSize)
        return true;

    auto live = usedTexels - releasedTexels + (std::int64_t) width * height;

    return live * 2 <= (std::int64_t) size * size;
}

CoverageAtlas::Slot CoverageAtlas::allocate(int width, int height)
{
    auto empty = Slot {};
    empty.uv = getOpaqueUV();

    if (width <= 0 || height <= 0)
        return empty;

    if (auto slot = placeOnShelf(width, height))
        return *slot;

    if (makeRoomFor(width, height))
    {
        if (auto slot = placeOnShelf(width, height))
            return *slot;
    }

    ++dropped;
    return empty;
}

bool CoverageAtlas::shrinkToFit()
{
    walksSinceGrow = std::min(walksSinceGrow + 1, maximumQuietWalks);
    walksSinceShrink = std::min(walksSinceShrink + 1, maximumQuietWalks);
    compactedThisWalk = false;
    compactionReplayed = false;

    if (!relocationAllowed || walksSinceGrow < quietWalksNeeded)
        return false;

    auto size = texture->width();
    auto target = initialSize;

    while (target < size
           && (!fitsEmptyShelf(widestSlot, tallestSlot, target)
               || usedTexels * 8 > (std::int64_t) target * target))
        target *= 2;

    if (target >= size)
        return false;

    repackAt(target);

    walksSinceGrow = 0;
    walksSinceShrink = 0;
    return true;
}

int CoverageAtlas::getQuietWalksToShrink() const
{
    return quietWalksNeeded;
}

GPU::TextureFormat CoverageAtlas::getFormat() const
{
    return format;
}

const GPU::Texture& CoverageAtlas::getTexture() const
{
    return *texture;
}

void CoverageAtlas::setRelocationAllowed(bool allowed)
{
    relocationAllowed = allowed;
}

void CoverageAtlas::forgetAllocations()
{
    compactionReplayed = compactedThisWalk;
    reset();
}

void CoverageAtlas::release(const Slot& slot)
{
    releasedTexels = std::min(
        releasedTexels + (std::int64_t) slot.width * slot.height, usedTexels);
}

std::uint32_t CoverageAtlas::generation() const
{
    return atlasGeneration;
}

int CoverageAtlas::getDroppedCount() const
{
    return dropped;
}

void CoverageAtlas::clearDroppedCount()
{
    dropped = 0;
}
} // namespace eacp::UI
