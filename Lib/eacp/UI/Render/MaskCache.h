#pragma once

#include "CoverageAtlas.h"

#include <eacp/GPUWidgets/Path/PathRasterizer.h>

#include <cstdint>
#include <unordered_map>

namespace eacp::UI
{
// Rasterized path coverage shared between shapes of the same geometry. A
// published slot may be rewritten by its publisher only until someone takes it.
class MaskCache
{
public:
    struct Entry
    {
        CoverageAtlas::Slot slot;
        Rect maskUV;
        Rect bounds;
    };

    // A new scale clears the cache.
    void setScale(float newScale);

    // Call together with CoverageAtlas::forgetAllocations.
    void clear();

    // `phase` is PathRasterizer's pixel phase.
    static std::uint64_t keyFor(std::uint64_t geometryHash, Point phase);

    // Null on a miss. A hit is shared for good: its publisher may no longer
    // rasterize over the slot. `variant` tells apart masks of one path made in
    // different ways.
    const Entry* take(std::uint64_t key,
                      const GPUWidgets::Path& path,
                      GPUWidgets::FillRule rule,
                      Point phase = {},
                      std::uint64_t variant = 0);

    // Ignored when the key is already published.
    void publish(std::uint64_t key,
                 const GPUWidgets::Path& path,
                 GPUWidgets::FillRule rule,
                 const Entry& entry,
                 Point phase = {},
                 std::uint64_t variant = 0);

    // False when someone took the entry; the publisher must then allocate
    // another slot.
    bool reclaim(std::uint64_t key);

    int getEntryCount() const;

    int getSharedCount() const;
    void clearSharedCount();

private:
    struct Record
    {
        GPUWidgets::Path path;
        GPUWidgets::FillRule rule = GPUWidgets::FillRule::NonZero;
        Point phase;
        std::uint64_t variant = 0;

        Entry entry;

        bool taken = false;
    };

    std::unordered_map<std::uint64_t, Record> entries;

    float scale = 0.f;
    int shared = 0;
};
} // namespace eacp::UI
