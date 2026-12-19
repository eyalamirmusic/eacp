#pragma once

#include "../Path/Path.h"

#include <eacp/Core/Utils/Pimpl.h>
#include <eacp/GPU/View/GPUView.h>

namespace eacp::GPU
{
class Frame;
}

namespace eacp::GPUWidgets
{
// A GPUView that fills and strokes a tessellated Path.
class PathView : public GPU::GPUView
{
public:
    PathView();
    ~PathView() override;

    void setPath(const Path& newPath);

    // Opaque white by default.
    void setFillColor(const Graphics::Color& color);

    // Start and end points are in path coordinates.
    void setFillGradient(const Graphics::LinearGradient& gradient);

    void setFilled(bool filled);

    // Drawn over the fill; the width is in path units, 0 (the default) for none.
    void setStrokeColor(const Graphics::Color& color);
    void setStrokeWidth(float width);

    void setBackgroundColor(const Graphics::Color& color);

    // Stretched to fill the view; {0, 0} (the default) maps 1:1 to the view's
    // point bounds.
    void setCoordinateSpace(float width, float height);

    void render(GPU::Frame& frame) override;

private:
    struct Impl;
    Pimpl<Impl> impl;
};
} // namespace eacp::GPUWidgets
