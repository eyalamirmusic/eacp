#pragma once

#include "SVGAttributes.h"

#include <eacp/GPUWidgets/Path/PathRasterizer.h>

#include <optional>

namespace eacp::SVG
{
struct ClipRegion
{
    GPUWidgets::Path path;
    GPUWidgets::FillRule rule = GPUWidgets::FillRule::NonZero;

    // False when the reference named no <clipPath>: draw unclipped.
    bool resolved = false;

    bool isEmpty() const;
};

// In the referencing element's units; `flatness` is in those units too.
ClipRegion resolveClipPath(const std::string& reference,
                           const ElementsById& byId,
                           const Graphics::Rect& objectBounds,
                           const Viewport& viewport,
                           float flatness);

std::optional<Graphics::Rect> asAxisAlignedRect(const GPUWidgets::Path& path);

// True for clipPathUnits="objectBoundingBox".
bool clipUsesBoundingBox(const std::string& reference, const ElementsById& byId);
} // namespace eacp::SVG
