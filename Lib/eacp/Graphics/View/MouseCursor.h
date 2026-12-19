#pragma once

#include "../Primitives/Primitives.h"

#include <memory>

namespace eacp::Graphics
{

class Image;

// Cheap to copy and compare; an image cursor keeps its own copy of the image.
class MouseCursor
{
public:
    enum class Shape
    {
        Default,

        IBeam,

        PointingHand,

        ResizeLeftRight,
        ResizeUpDown,

        Crosshair
    };

    using enum Shape;

    MouseCursor(Shape shapeToUse = Shape::Default);

    // `hotspot` is in image pixels from the top-left; `scale` is image pixels per
    // point. An invalid image is the arrow.
    MouseCursor(const Image& image, Point hotspot, float scale = 1.f);

    // Default for an image cursor.
    Shape getShape() const;

    bool isImage() const;

    // Image cursors only; an invalid image, a zero hotspot and 1 otherwise.
    Image getImage() const;
    Point getHotspot() const;
    float getScale() const;

    bool operator==(const MouseCursor& other) const;

    // Shared by every copy, released with the last. Null for a named shape.
    std::shared_ptr<void>* getNativeCache() const;

private:
    struct Custom;

    Shape shape = Shape::Default;
    std::shared_ptr<Custom> custom;
};

} // namespace eacp::Graphics
