#pragma once

#include "../Render/Gradient.h"

#include <eacp/Canvas/Gradient.h>

#include <optional>

namespace eacp::UI
{
// A gradient as the canvas takes it. A radial one grows from a point at `start`.
struct CanvasGradient
{
    Gradient::Kind kind = Gradient::Kind::Linear;
    Vector<Canvas::GradientStop> stops;
    Canvas::Point start;
    Canvas::Point end;
    double radius = 0.0;
    Canvas::Transform toCanvas;
};

// A repeated or reflected gradient as stops for a longer one that is not.
// Lengths are in canvas pixels.
class RepeatedGradient
{
public:
    // `period` is finite and has a stop, all within 0 to 1.
    RepeatedGradient(const CanvasGradient& period, bool isReflectedToUse);

    bool isShorterThanAPixel() const { return !(periodLength >= 1.0); }

    // One that shows the same over `area`, within the canvas. Nothing where that
    // takes too long a gradient or too much work.
    std::optional<CanvasGradient> over(const Canvas::Rect& area) const;

    // What the periods blend into from afar.
    Color getAverageColour() const;

private:
    struct Range
    {
        double nearest = 0.0;
        double farthest = 0.0;
    };

    struct Place
    {
        double period = 0.0;
        double along = 0.0;
        bool isBackwards = false;
    };

    void placeLinear(const CanvasGradient& period);
    void placeRadial(const CanvasGradient& period);

    Range rangeOver(const Canvas::Rect& area) const;
    double distanceFromCentre(Canvas::Point point) const;

    Place placeOf(double t) const;
    Canvas::GradientStop colourAt(double t) const;

    // The first stop or end of a period past t.
    double nextBend(double t) const;

    Gradient::Kind kind;
    bool isReflected;

    // In order.
    Vector<Canvas::GradientStop> stops;
    double periodLength = 0.0;

    // Linear: the direction across the bands, and how far along it from the
    // start the canvas's origin is.
    Canvas::Point direction;
    double originDistance = 0.0;

    // Radial: from the unit circle, its longer axis along x.
    Canvas::Transform fromUnitCircle;
};
} // namespace eacp::UI
