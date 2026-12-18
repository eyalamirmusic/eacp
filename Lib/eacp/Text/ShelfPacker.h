#pragma once

#include <eacp/Core/Utils/Containers.h>

#include <optional>

namespace eacp::Text
{
struct PackedRect
{
    int x = 0;
    int y = 0;
};

// Packs rectangles of similar height into rows (shelves), first fit.
class ShelfPacker
{
public:
    ShelfPacker(int width, int height, int padding = 1);

    // Nothing when it does not fit. The origin is inside the padding.
    std::optional<PackedRect> add(int width, int height);

    // Forgets every placement; the caller is responsible for the pixels.
    void clear();

    void reset(int width, int height);

    // Keeps every placement. A smaller size is ignored.
    void grow(int width, int height);

    constexpr int width() const { return atlasWidth; }
    constexpr int height() const { return atlasHeight; }

    // Fraction of the area handed out, padding included.
    float occupancy() const;

private:
    struct Shelf
    {
        int y = 0;
        int height = 0;
        int penX = 0;
    };

    static constexpr int heightSlack = 2;

    int atlasWidth = 0;
    int atlasHeight = 0;
    int padding = 1;
    int nextShelfY = 0;
    long long usedArea = 0;

    Vector<Shelf> shelves;
};
} // namespace eacp::Text
