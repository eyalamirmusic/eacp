#pragma once

#include "../Common.h"

#include <eacp/GPU/Texture/Texture.h>

#include <cstdint>
#include <limits>
#include <optional>

namespace eacp::UI
{
// The shared coverage texture paths rasterize into. Growing, compacting or
// shrinking moves every slot already handed out: see generation().
class CoverageAtlas
{
public:
    // Zero width when the allocation failed.
    struct Slot
    {
        int x = 0;
        int y = 0;
        int width = 0;
        int height = 0;

        Rect uv;
    };

    CoverageAtlas();

    const GPU::Texture& getTexture() const;

    // What a shape with no mask samples.
    Rect getOpaqueUV() const;

    // Sizes in device pixels. Fails when the mask is larger than the largest
    // atlas, or needs room while relocation is not allowed.
    Slot allocate(int width, int height);
    void release(const Slot& slot);

    // When false, an allocation that would grow or compact is refused and
    // counted in getDroppedCount().
    void setRelocationAllowed(bool allowed);

    // Only when nothing holds a slot any more.
    void forgetAllocations();

    Rect uvFor(int x, int y, int width, int height) const;

    // True when the last allocate() moved every slot. Cleared by the call.
    bool takeMovedFlag();

    // Bumped whenever every uv already handed out becomes stale.
    std::uint32_t generation() const;

    int getDroppedCount() const;
    void clearDroppedCount();

    // Reserved room, not written coverage, as a fraction of the atlas.
    float getFillFraction() const;

    int getWidth() const;
    int getHeight() const;

    GPU::TextureFormat getFormat() const;

    // Call once per walk. Moves every slot without raising the moved flag, so
    // the caller must rasterize everything again; refused while relocation is
    // not allowed, and until getQuietWalksToShrink() walks pass without a grow.
    bool shrinkToFit();

    int getQuietWalksToShrink() const;
    void setQuietWalksToShrink(int walks);

    static constexpr int defaultQuietWalksToShrink = 120;

private:
    struct Shelf
    {
        int y = 0;
        int height = 0;
        int x = 0;
        bool empty = true;
    };

    std::optional<Slot> placeOnShelf(int width, int height);
    Shelf* findShelf(int width, int height);
    bool makeRoomFor(int width, int height);
    bool shouldCompactFor(int width, int height) const;

    bool isShelfEmpty() const;

    void repackAt(int size);
    void resizeTo(int size);
    void seedOpaqueTexel();

    void reset();

    std::optional<GPU::Texture> texture;

    Vector<Shelf> shelves;

    std::int64_t usedTexels = 0;
    std::int64_t releasedTexels = 0;

    int widestSlot = 0;
    int tallestSlot = 0;

    GPU::TextureFormat format = GPU::TextureFormat::RGBA8Unorm;

    int walksSinceGrow = 0;
    int walksSinceShrink = std::numeric_limits<int>::max() / 2;
    int quietWalksNeeded = 0;
    int maximumQuietWalks = 0;

    bool compactedThisWalk = false;
    bool compactionReplayed = false;

    bool relocationAllowed = true;
    bool moved = false;
    int dropped = 0;

    std::uint32_t atlasGeneration = 0;
};
} // namespace eacp::UI
