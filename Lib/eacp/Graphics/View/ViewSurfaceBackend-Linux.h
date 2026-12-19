#pragma once

#include "View-Linux.h"

#include <memory>

namespace eacp::Graphics
{
class View;

// Destroyed after the record's onLost has fired.
class ViewSurfaceNative
{
public:
    virtual ~ViewSurfaceNative() = default;

    // True when the pixel size or the scale changed.
    virtual bool applyGeometry() = 0;

    // Answered by the record's onFrameDone.
    virtual void requestFrame() = 0;

    // `sibling` is another child of the same window.
    virtual void placeAbove(const NativeSurfaceHandle&) {}
};

class ViewSurfaceBackend
{
public:
    virtual ~ViewSurfaceBackend() = default;

    // Fills in `record`'s handle, pixel size and scale. Null on failure.
    virtual std::unique_ptr<ViewSurfaceNative>
        createSurface(View& view, ViewSurface& record) = 0;
};
} // namespace eacp::Graphics
