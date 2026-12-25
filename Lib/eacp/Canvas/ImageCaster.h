#pragma once

#include "Image.h"

namespace eacp::Canvas
{
// The alpha an upright image casts its shadow from, which is not always the alpha it
// draws.
class ImageCaster
{
public:
    // The image and rectangle hold pixels. The rectangle is y up from the bottom of a
    // canvas `canvasHeight` high; the area holds the pixels that can cast. Rows far
    // from the area to keep, which holds the area, are left out before sampling.
    ImageCaster(const ImageView& imageToUse,
                const Rect& rectToUse,
                int canvasHeight,
                const PixelBox& area,
                const PixelBox& areaToKeep);

    // The pixels of the area the image touches.
    const PixelBox& getPixelBox() const { return box; }

    // Of the pixels in the pixel box, which is not empty.
    Mask getAlpha(Interpolation quality) const;

private:
    struct Axes
    {
        ImageAxis across;
        ImageAxis down;
    };

    // From the pixel box's corner, y down.
    Rect getRectWithinBox() const;

    // The axes of an image of this many samples, from the pixel box's corner.
    Axes axesOf(int width, int height) const;

    ImageView image;
    Rect rect;
    PixelBox box;

    // From the pixel box's top.
    std::array<int, 2> pixelRowsToKeep = {};

    // How far the pixel box ends above the canvas's bottom.
    int boxBottom = 0;

    // In canvas pixels, rows from the top.
    double top = 0.0;

    // Whether a side of the rectangle cuts through a pixel of the box.
    bool isCut = false;
    bool isAtWholePixels = false;
};

// The same for an image under any transform that TransformedImageSampler can sample.
class TransformedImageCaster
{
public:
    // The transform maps the rectangle's space to a canvas `canvasHeight` high, both
    // y up; the area holds the pixels that can cast.
    TransformedImageCaster(const ImageView& imageToUse,
                           const Rect& rectToUse,
                           const Transform& transform,
                           int canvasHeight,
                           const PixelBox& area);

    // The box around the pixels of the area the image touches.
    const PixelBox& getPixelBox() const { return box; }

    // Of the pixels in the pixel box, which is not empty.
    Mask getAlpha(Interpolation quality) const;

private:
    ImageView image;
    Rect rect;
    PixelBox box;

    // To pixels from the pixel box's corner, y down.
    Transform toBox;
};
} // namespace eacp::Canvas
