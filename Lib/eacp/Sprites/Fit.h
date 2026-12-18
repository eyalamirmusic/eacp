#pragma once

#include <eacp/Graphics/Primitives/Primitives.h>

namespace eacp::Sprites
{
using Graphics::Rect;

enum class Fit
{
    Stretch,
    Contain,
    Cover
};

// Centred in the area.
Rect fitRect(
    float areaWidth, float areaHeight, int imageWidth, int imageHeight, Fit fit);
} // namespace eacp::Sprites
