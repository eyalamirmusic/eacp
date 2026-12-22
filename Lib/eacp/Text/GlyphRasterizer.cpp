#include "GlyphRasterizer.h"

#include <eacp/Core/Platform/Platform.h>

#include <algorithm>
#include <cmath>

namespace eacp::Text
{
namespace
{
SubpixelGrid coreGraphicsGrid(float pixelSize)
{
    constexpr auto onePhaseFromSize = 100.f / 3.f;
    constexpr auto maxPhases = 5;

    const auto phases = std::ceil(onePhaseFromSize / std::max(pixelSize, 1.f));

    return {std::clamp((int) phases, 1, maxPhases), true};
}
} // namespace

FontMetrics GlyphRasterizer::metrics(FontStyle style) const
{
    return metrics(variantOf(style));
}

SubpixelGrid GlyphRasterizer::subpixelGrid() const
{
    if (Platform::isApple())
        return coreGraphicsGrid(request().pixelSize());

    return {};
}
} // namespace eacp::Text
