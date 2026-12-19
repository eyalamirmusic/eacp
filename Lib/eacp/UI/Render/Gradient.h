#pragma once

#include "../Common.h"

#include <eacp/GPUWidgets/Path/AffineTransform.h>

namespace eacp::UI
{
enum class GradientSpread
{
    Pad,
    Reflect,
    Repeat
};

struct Gradient
{
    enum class Kind
    {
        Linear,

        // SVG's focal point is ignored: drawn concentric.
        Radial
    };

    Kind kind = Kind::Linear;

    // `start` is a radial gradient's centre.
    Point start;
    Point end;
    float radius = 0.f;

    // Applied after the placement above; SVG's gradientTransform.
    GPUWidgets::AffineTransform transform;

    GradientSpread spread = GradientSpread::Pad;

    // Any order, any position: sorted and clamped to 0..1 when baked.
    Vector<GradientStop> stops;

    // juce::ColourGradient's argument order.
    static Gradient
        linear(Point from, const Color& fromColour, Point to, const Color& toColour);

    // Reaches `edgeColour` at the distance from `centre` to `edge`.
    static Gradient radial(Point centre,
                           const Color& centreColour,
                           Point edge,
                           const Color& edgeColour);

    static Gradient
        vertical(const Color& top, float topY, const Color& bottom, float bottomY);
    static Gradient
        vertical(const Color& top, const Color& bottom, const Rect& area);
    static Gradient
        horizontal(const Color& left, float leftX, const Color& right, float rightX);
    static Gradient
        horizontal(const Color& left, const Color& right, const Rect& area);

    Gradient& addStop(float position, const Color& colour);

    bool isEmpty() const;
};

// A gradient resolved against the ramp texture and the space it is drawn in.
struct GradientFill
{
    enum class Kind
    {
        None,
        Linear,
        Radial
    };

    Kind kind = Kind::None;

    // Into the segment (0, 0)-(1, 0) for Linear, the unit circle for Radial.
    GPUWidgets::AffineTransform toGradientSpace;

    GradientSpread spread = GradientSpread::Pad;

    // Negative when there is no gradient.
    float rampV = -1.f;

    constexpr bool isEmpty() const { return kind == Kind::None; }
};
} // namespace eacp::UI
