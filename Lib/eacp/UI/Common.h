#pragma once

#include <eacp/Core/Utils/Common.h>
#include <eacp/Graphics/Primitives/Primitives.h>
#include <eacp/Text/Font.h>

namespace eacp::UI
{
using Color = eacp::Graphics::Color;
using Point = eacp::Graphics::Point;
using Rect = eacp::Graphics::Rect;
using Insets = eacp::Graphics::Insets;
using GradientStop = eacp::Graphics::GradientStop;

using Font = eacp::Text::Font;
using FontStyle = eacp::Text::FontStyle;
using FontMetrics = eacp::Text::FontMetrics;

// The platform's stock UI face, the proportional sibling of
// Text::defaultMonospaceFamily.
const char* defaultUIFontFamily();

// True when `outer` covers every point of `inner`.
bool contains(const Rect& outer, const Rect& inner);

bool sameRect(const Rect& a, const Rect& b);

struct CornerRadii
{
    static CornerRadii all(float radius);

    float topLeft = 0.f;
    float topRight = 0.f;
    float bottomRight = 0.f;
    float bottomLeft = 0.f;
};

// A side of zero is not drawn.
struct BorderWidths
{
    static BorderWidths all(float width);

    bool isEmpty() const;

    float left = 0.f;
    float top = 0.f;
    float right = 0.f;
    float bottom = 0.f;
};

// An empty rect, or one whose radii are all zero, draws uncut.
struct RoundedRect
{
    bool isEmpty() const;
    bool isRounded() const;

    Rect rect {};
    CornerRadii radii {};
};

// Where two corners on one side ask for more than the side is long, all four
// shrink by the same factor (CSS Backgrounds 3, 5.5).
CornerRadii fittedRadii(const RoundedRect& shape);

// `tint` multiplies every texel, alpha included; `mix` then pulls the colour
// channels towards its own by its alpha, leaving transparent texels transparent.
struct ImageStyle
{
    Color tint = Color::white();
    Color mix = Color::transparent();
    float opacity = 1.f;
};
} // namespace eacp::UI
