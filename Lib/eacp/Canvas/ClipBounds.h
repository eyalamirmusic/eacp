#pragma once

#include "Flatten.h"
#include "Mask.h"

#include <optional>

namespace eacp::Canvas
{
// The pixels a box clip touches, its sides snapped to 1/256 pixel, in a bitmap
// `width` by `height`.
std::optional<PixelBox> pixelsOfRect(const Rect& rect, int width, int height);

// The rect grown to whole pixels, its part in `area` of a canvas `height` high.
PixelBox wholePixelsOf(const Rect& rect, const PixelBox& area, int height);

// The box of the pixels of `area` a path clip touches, some perhaps with no
// coverage, in a bitmap `height` high.
std::optional<PixelBox> pixelsOfOutline(const Vector<Polygon>& outline,
                                        const PixelBox& area,
                                        int height);

// The box clips and path clips set so far, and the box of the pixels they
// touch, some perhaps with no coverage.
class ClipExtent
{
public:
    void addBox(const Rect& bounds);
    void addPath(const Vector<Polygon>& outline);

    // The intersection of the box clips, nullopt before the first.
    const std::optional<Rect>& getBoxes() const { return boxes; }

    // The whole bitmap with no clip, nullopt when the clips miss each other.
    std::optional<PixelBox> getPixelBox(int width, int height) const;

    // The same within `area` of a canvas `height` high.
    std::optional<PixelBox> getPixelBox(const PixelBox& area, int height) const;

private:
    std::optional<Rect> boxes;
    Vector<Vector<Polygon>> paths;
};
} // namespace eacp::Canvas
