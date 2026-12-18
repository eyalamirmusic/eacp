#pragma once

#include "SVGElement.h"

#include <eacp/GPUWidgets/Path/AffineTransform.h>
#include <eacp/UI/Render/Gradient.h>

namespace eacp::SVG
{
UI::GradientSpread parseSpreadMethod(const std::string& value);

Vector<UI::GradientStop> parseGradientStops(const SVGElement& gradient);

// Empty when `id` names no gradient with stops; `objectBounds` in document units.
UI::Gradient resolveGradient(const std::string& id,
                             const ElementsById& byId,
                             const Graphics::Rect& objectBounds,
                             const Graphics::Rect& viewport,
                             const GPUWidgets::AffineTransform& transform);
} // namespace eacp::SVG
