#pragma once

#include <eacp/Core/Utils/Common.h>
#include <eacp/Graphics/Primitives/Primitives.h>
#include <eacp/Text/Font.h>

namespace eacp::UI
{
// Aliases rather than `using namespace eacp::Graphics`, because this module
// declares a class called Graphics: pulling the namespace in would make every
// later mention of `Graphics::` ambiguous at best and silently resolve to the
// painter at worst. Naming the three types the module actually spells a few
// hundred times leaves `Graphics` free to be the painter, which is the name a
// paint() signature wants.
using Color = eacp::Graphics::Color;
using Point = eacp::Graphics::Point;
using Rect = eacp::Graphics::Rect;
using GradientStop = eacp::Graphics::GradientStop;

// A face to draw a run of text in. Text::Font rather than Graphics::Font, which
// is the native tier's CoreText object: this one is a value naming a family, a
// size and a style, and what resolves it is the glyph atlas every component in
// the tree shares.
using Font = eacp::Text::Font;
using FontStyle = eacp::Text::FontStyle;
using FontMetrics = eacp::Text::FontMetrics;

// The platform's stock UI face, the proportional sibling of
// Text::defaultMonospaceFamily. Same reasoning: no family name ships on all
// three systems, and asking for a literal one gets a substitute on the others.
const char* defaultUIFontFamily();

// True when `outer` covers every point of `inner`. The clip logic asks this of
// every primitive drawn, and Rect offers contains(Point) only.
bool contains(const Rect& outer, const Rect& inner);

bool sameRect(const Rect& a, const Rect& b);

// One radius per corner, clockwise from the top-left: the order CSS lists them
// in, and the reason there are four rather than one.
struct CornerRadii
{
    static CornerRadii all(float radius);

    float topLeft = 0.f;
    float topRight = 0.f;
    float bottomRight = 0.f;
    float bottomLeft = 0.f;
};

// One width per side of an outline, in the order a rect's edges are read left
// to right, top to bottom. A side of zero is not drawn at all, which is how a
// box gets a rule along one edge and nothing on the others.
struct BorderWidths
{
    static BorderWidths all(float width);

    bool isEmpty() const;

    float left = 0.f;
    float top = 0.f;
    float right = 0.f;
    float bottom = 0.f;
};

// A rectangle whose corners are rounded, each by its own radius. A draw that
// takes one cuts by it only where it is rounded: an empty rect, or one whose
// radii are all zero, is uncut -- a square cut being the clip's job.
struct RoundedRect
{
    bool isEmpty() const;
    bool isRounded() const;

    Rect rect {};
    CornerRadii radii {};
};

// The radii the rect can actually hold. Where two corners on one side ask for
// more than the side is long, all four shrink by the same factor -- CSS
// Backgrounds 3 5.5 -- so the shape keeps its proportions rather than folding
// through itself. One radius for all four is clamped to half the shorter side,
// which is what fillRoundedRect does.
CornerRadii fittedRadii(const RoundedRect& shape);

// How a picture is coloured on its way to the screen. `tint` multiplies every
// sampled texel, alpha included, so opaque white is the picture as it is and a
// tint's alpha fades it as `opacity` does. `mix` then pulls the tinted colour
// towards its own by its alpha -- mix(texel * tint, mix, mix.a) on the colour
// channels alone, so what was transparent stays transparent: an overlay that
// lands on the picture and not on the holes in it.
struct ImageStyle
{
    Color tint = Color::white();
    Color mix = Color::transparent();
    float opacity = 1.f;
};
} // namespace eacp::UI
