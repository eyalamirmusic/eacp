#pragma once

#include "Color.h"
#include "Mask.h"
#include "Path.h"

#include <array>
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
// The most cells a ramp has: a gradient whose ramp would need more, about 4.2
// million pixels long, draws nothing.
constexpr int largestGradientCells = (1 << 22) - 1;

class GradientRamp
{
public:
    // Stops in any order; those at one location keep their order. A NaN
    // location is taken as 0 and others clamped to +-1e30, a NaN colour part
    // as 0; cellCount is clamped to 0 to largestGradientCells.
    GradientRamp(Vector<GradientStop> stops, int cellCount);

    // The cells of a gradient spanning `length` pixels, or
    // largestGradientCells + 1 for a length needing more, or NaN.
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

// The rank, 0 to 255, at (column, row) of the dither tile: a channel rounds up
// where its 256ths are above it.
int ditherRank(int column, int row);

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

    // The corners, in the bitmap, of the rectangle CoreGraphics bounds an
    // unextended radial gradient by: a rectangle in user space along the line
    // of centres (along x when they meet), around the larger circle when one
    // holds the other and from -r0 to d + r1 otherwise, max(r0, r1) either
    // side, cut down to the reach of the corners of `area` (in the bitmap)
    // along and across that line.
    Vector<Point> boundingShape(const Vector<Point>& area) const;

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

    friend class RadialGradientCells;
};

// The ramp cell for a t: -1 at t = 0 and below or NaN, the cell count at 1 and
// above.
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

    // t times the cell count at a pixel centre is atOrigin + perColumn * x +
    // perRow * rowFromTop, with 32 fractional bits; empty when any of the three
    // is 2^62 or more.
    std::int64_t getPerColumn() const { return perColumn; }
    std::int64_t getPerRow() const { return perRow; }
    std::int64_t getAtOrigin() const { return atOrigin; }

private:
    std::int64_t perColumn = 0;
    std::int64_t perRow = 0;
    std::int64_t atOrigin = 0;
    int cells = 0;
};

// floor(sqrt(high * 2^64 + low) + 0.5) for a value below 2^96, exactly: the
// double square root corrected by integer squares. The 48-step digit method of
// Canvas/Gradient/roundedSquareRoot gives the same root with integers alone.
std::uint64_t roundedSquareRoot(std::uint64_t high, std::uint64_t low);

// (high * 2^64 + low) / divisor rounded to nearest, at most 2^47, for a divisor
// below 2^47, in 47 steps of 64-bit integer arithmetic.
std::uint64_t
    roundedQuotient(std::uint64_t high, std::uint64_t low, std::uint64_t divisor);

// The ramp cell under each pixel centre of a radial gradient in integers alone,
// so that every machine with 32-bit integer arithmetic finds the same cells.
// t times the cell count is B +- sqrt(Wx^2 + Wy^2 - S^2), or (Wx^2 + Wy^2 - S^2)
// / B where the circles touch inside (|end centre - start centre| = |end radius -
// start radius|). Each of B, Wx, Wy and S is affine in the pixel's column and
// row: coefficients with 40 fractional bits, 64-bit sums, values with 24
// fractional bits under 2^22, the sum of squares in 96 bits, its square root or
// the quotient in 48 or 47 steps. Empty for a field whose values leave those
// ranges in a bitmap `width` by `height`, which then needs RadialField::at
// instead.
class RadialGradientCells
{
public:
    RadialGradientCells(const RadialField& field,
                        int cellCount,
                        int width,
                        int height);

    bool isEmpty() const { return cells == 0; }

    // Nothing where no circle of t allowed by `extent` passes through the pixel.
    std::optional<GradientSample>
        at(int x, int rowFromTop, GradientExtent extent) const;

    struct Affine
    {
        std::int64_t perColumn = 0;
        std::int64_t perRow = 0;
        std::int64_t atOrigin = 0;

        std::int64_t at(int x, int rowFromTop) const;
    };

    // B, Wx, Wy and S.
    const Affine& getMiddle() const { return middle; }
    const Affine& getSpreadX() const { return spreadX; }
    const Affine& getSpreadY() const { return spreadY; }
    const Affine& getCross() const { return cross; }

    // A root p is left out where radiusSign * (p - radiusLimit) < 0: its circle's
    // radius would be negative.
    std::int64_t getRadiusLimit() const { return radiusLimit; }
    int getRadiusSign() const { return radiusSign; }

    // The circles touch inside: one root, a quotient.
    bool isTouching() const { return touching; }

private:
    Affine middle;
    Affine spreadX;
    Affine spreadY;
    Affine cross;
    std::int64_t radiusLimit = 0;
    int radiusSign = 0;
    int cells = 0;
    bool touching = false;
};

// The pixels of a mask other than zero, rows from the top; right and bottom are
// one past the last.
struct PixelBox
{
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;
};

std::optional<PixelBox> coveredPixels(const Mask& coverage);

// The column of the dither tile for column x, counted from the tile origin, of
// a gradient whose t is constant along rows.
int columnOfConstantRows(int x);

// What drawing a linear gradient over the covered pixels of a bitmap `height`
// high takes besides its per-pixel work: the ramp, the cells, and the dither
// tile's origin (column, row from the top). Nothing when nothing is drawn:
// also for a point, radius or transform with a NaN or infinite part, a ramp of
// more than largestGradientCells, or linear positions of 2^61 or more over the
// covered pixels.
struct LinearGradientPlan
{
    GradientRamp ramp;
    LinearGradientCells cells;
    std::array<int, 2> tileOrigin;

    int tileColumn(int x) const;
};

std::optional<LinearGradientPlan>
    planLinearGradient(const Vector<GradientStop>& stops,
                       Point start,
                       Point end,
                       GradientExtent extent,
                       const Transform& transform,
                       const PixelBox& covered,
                       int height);

// The same for a radial gradient on a bitmap `width` by `height`. `cells` is
// empty where the field needs RadialField::at in doubles.
struct RadialGradientPlan
{
    RadialField field;
    GradientRamp ramp;
    RadialGradientCells cells;
    std::array<int, 2> tileOrigin;

    // The gradient grows from its centre under a CTM with no vertical part in x:
    // its dither columns are halved, or as for constant rows past the end circle.
    bool halvesColumns = false;

    int tileColumn(int x, int rowFromTop, int height) const;
};

std::optional<RadialGradientPlan>
    planRadialGradient(const Vector<GradientStop>& stops,
                       Point startCentre,
                       double startRadius,
                       Point endCentre,
                       double endRadius,
                       GradientExtent extent,
                       const Transform& transform,
                       const PixelBox& covered,
                       int width,
                       int height);
} // namespace eacp::Canvas
