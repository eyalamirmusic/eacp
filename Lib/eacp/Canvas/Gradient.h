#pragma once

#include "Color.h"
#include "Path.h"

#include <cstdint>
#include <optional>

namespace eacp::Canvas
{
// A CGGradient colour stop: sRGB with straight alpha, each part clamped to 0 to 1.
struct GradientStop
{
    double location = 0.0;
    double red = 0.0;
    double green = 0.0;
    double blue = 0.0;
    double alpha = 1.0;
};

// CGGradientDrawingOptions.
struct GradientExtent
{
    bool beforeStart = false;
    bool afterEnd = false;
};

// A premultiplied colour in 256ths of an 8-bit level, 0 to 65280 per channel.
struct Rgba16
{
    std::uint16_t r = 0;
    std::uint16_t g = 0;
    std::uint16_t b = 0;
    std::uint16_t a = 0;

    bool operator==(const Rgba16&) const = default;
};

// A gradient's colours at the centres of equal cells of t in 0 to 1, with its
// colours at t = 0 and t = 1 either side: the last stop at 0 or below (else the
// first stop) and the last stop.
class GradientRamp
{
public:
    // Stops in any order; those at one location keep their order.
    GradientRamp(Vector<GradientStop> stops, int cellCount);

    // The cells of a gradient spanning `length` pixels.
    static int cellCountFor(double length);

    // -1 is the colour at t = 0, getCellCount() the colour at t = 1.
    Rgba16 at(int cell) const;

    int getCellCount() const { return (int) colours.size() - 2; }

private:
    Vector<Rgba16> colours;
};

// False for stops CoreGraphics draws nothing with: none, or a location outside
// 0 to 1.
bool isDrawable(const Vector<GradientStop>& stops);

// The colour rounded to 8 bits per channel by CoreGraphics' 16 x 16 dither, at
// (column, row) of its tile.
Rgba8 dither(Rgba16 colour, int column, int row);

// Where a pixel centre falls along a gradient: a cell of the ramp, before the
// start or after the end.
struct GradientSample
{
    enum class Place
    {
        beforeStart,
        inside,
        afterEnd
    };

    Place place = Place::inside;
    int cell = 0;
};

// t of a linear gradient at a point of the bitmap: t = x * perX + y * perY + atZero,
// 0 at the start and 1 at the end, constant across the axis in user space. A start
// equal to the end runs to one unit along user x.
struct LinearField
{
    LinearField(Point start, Point end, const Transform& transform);

    double at(Point p) const { return p.x * perX + p.y * perY + atZero; }

    // The length of start to end in the bitmap, 0 when the gradient is empty.
    double length() const { return span; }

    double perX = 0.0;
    double perY = 0.0;
    double atZero = 0.0;
    double span = 0.0;
};

// The corners, in the bitmap, of the rectangle CoreGraphics bounds an unextended
// linear gradient by: from start to end along the axis in user space, and across
// it as far as the corners of `area` (in the bitmap) reach. Empty when the
// transform cannot be inverted.
Vector<Point> linearBoundingShape(Point start,
                                  Point end,
                                  const Transform& transform,
                                  const Vector<Point>& area);

// t of a radial gradient between two circles in user space, at a point of the
// bitmap: the largest t whose circle passes through the point with a radius of
// at least 0, within 0 to 1 or past the ends `extent` allows.
class RadialField
{
public:
    RadialField(Point startCentre,
                double startRadius,
                Point endCentre,
                double endRadius,
                const Transform& transform);

    bool isEmpty() const { return empty; }

    std::optional<double> at(Point p, GradientExtent extent) const;

    // (|end centre - start centre| + |end radius - start radius|) times the
    // transform's stretch along the line of centres, or along x when they meet.
    double length() const { return span; }

    // The circles' centres meet and the start circle is a point.
    bool growsFromItsCentre() const { return fromCentre; }

    // Both circles are the same point.
    bool isSinglePoint() const { return fromCentre && endRadius == 0.0; }

    // The horizontal line at `y` in the bitmap passes above or below the end
    // circle.
    bool isRowPastEndCircle(double y) const;

    // The corners of the shape CoreGraphics bounds an unextended radial gradient
    // by, in the bitmap; empty when it uses the whole clip instead.
    Vector<Point> boundingShape() const;

private:
    Point centre;
    double radius = 0.0;
    Point endCentre;
    double endRadius = 0.0;
    Point centreStep;
    double radiusStep = 0.0;
    double quadratic = 0.0;
    Transform toUser;
    Transform toDevice;
    double span = 0.0;
    bool empty = true;
    bool fromCentre = false;
};

// The ramp cell for a t: -1 at t = 0 and below, the cell count at 1 and above.
GradientSample sampleOf(double t, int cellCount);

// The ramp cell under each pixel centre of a linear gradient, in 64-bit fixed
// point, for a bitmap `height` high.
class LinearGradientCells
{
public:
    LinearGradientCells(const LinearField& field, int cellCount, int height);

    bool isEmpty() const { return cells == 0; }
    bool isConstantAlongRows() const { return perColumn == 0; }

    GradientSample at(int x, int rowFromTop) const;

private:
    std::int64_t perColumn = 0;
    std::int64_t perRow = 0;
    std::int64_t atOrigin = 0;
    int cells = 0;
};
} // namespace eacp::Canvas
