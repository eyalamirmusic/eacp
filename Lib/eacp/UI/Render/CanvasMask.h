#pragma once

#include "../Common.h"

#include <eacp/Canvas/ParallelRasterizer.h>
#include <eacp/GPUWidgets/Path/PathRasterizer.h>
#include <eacp/GPUWidgets/Path/PathStroker.h>

namespace eacp::UI
{
Canvas::Path toCanvasPath(const GPUWidgets::Path& path);
Canvas::FillRule toCanvasFillRule(GPUWidgets::FillRule rule);

// A path's coverage by eacp-canvas, on the pixel grid GPUWidgets::PathRasterizer
// places the same path on.
class CanvasMask
{
public:
    // The phase is PathRasterizer's, in device pixels.
    void setFill(const GPUWidgets::Path& path,
                 GPUWidgets::FillRule rule,
                 float scale,
                 Point phase);

    void setStroke(const GPUWidgets::Path& centreline,
                   const GPUWidgets::StrokeStyle& style,
                   float scale,
                   Point phase);

    // Nothing to draw, a coordinate that is not finite, or isTooLarge.
    bool isEmpty() const { return width <= 0 || height <= 0; }

    // What is drawn has a side above Text::largestCanvasMaskSide.
    bool isTooLarge() const { return tooLarge; }

    int getWidth() const { return width; }
    int getHeight() const { return height; }

    // In path units: the bounds of what is drawn snapped out to whole pixels,
    // plus one.
    Rect getCoveredBounds() const { return covered; }

    // Refers to this mask's shape.
    Canvas::MaskRequest getRequest() const;

private:
    void clear();
    void placeOnMask(float scale, Point phase);

    // On the device's pixel grid until placeOnMask, in the mask's pixels
    // after it; y up in both.
    Canvas::DeviceStroke coverage;
    Canvas::FillRule fillRule = Canvas::FillRule::nonZero;

    Rect covered;
    int width = 0;
    int height = 0;
    bool tooLarge = false;
};
} // namespace eacp::UI
