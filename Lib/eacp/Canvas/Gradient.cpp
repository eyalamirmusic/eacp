#include "Gradient.h"

#include <algorithm>
#include <cmath>

namespace eacp::Canvas
{
namespace
{
constexpr int ditherRanks[16][16] = {
    {11, 67, 239, 105, 148, 56, 99, 12, 137, 79, 209, 101, 53, 248, 119, 39},
    {97, 191, 123, 6, 38, 183, 228, 120, 252, 157, 18, 145, 217, 75, 151, 177},
    {213, 49, 163, 204, 250, 71, 143, 26, 50, 202, 111, 35, 171, 1, 59, 227},
    {141, 83, 29, 134, 91, 176, 194, 84, 224, 64, 181, 233, 87, 195, 107, 21},
    {116, 242, 156, 58, 234, 113, 2, 130, 167, 96, 7, 127, 45, 135, 244, 165},
    {186, 8, 219, 104, 17, 210, 46, 247, 24, 154, 238, 190, 78, 222, 31, 70},
    {54, 94, 42, 198, 170, 76, 146, 68, 214, 106, 57, 162, 16, 149, 100, 208},
    {236, 180, 138, 254, 121, 32, 188, 118, 178, 40, 206, 90, 251, 174, 4, 124},
    {158, 80, 20, 66, 150, 230, 88, 14, 243, 136, 28, 142, 112, 62, 200, 37},
    {226, 110, 193, 218, 52, 0, 203, 102, 223, 74, 196, 232, 48, 216, 129, 73},
    {166, 15, 133, 95, 172, 126, 44, 160, 60, 122, 168, 10, 85, 184, 23, 240},
    {51, 211, 34, 245, 72, 225, 182, 144, 22, 255, 98, 152, 246, 117, 147, 103},
    {89, 153, 187, 140, 9, 108, 30, 82, 212, 192, 55, 33, 179, 65, 205, 3},
    {253, 61, 115, 47, 197, 249, 155, 237, 114, 5, 132, 229, 93, 221, 41, 169},
    {201, 25, 231, 173, 86, 128, 63, 36, 92, 175, 69, 161, 13, 139, 81, 109},
    {131, 159, 77, 215, 19, 207, 164, 220, 189, 43, 241, 125, 199, 27, 185, 235},
};

constexpr auto cellBits = 32;
constexpr auto cellOne = std::int64_t {1} << cellBits;
constexpr auto tieTolerance = std::int64_t {1} << 12;
constexpr auto farLocation = 1e30;
constexpr auto farthestCorner = 1073741824.0;
constexpr auto linearPositionLimit = 2305843009213693952.0;

struct UnitColour
{
    float red = 0.0f;
    float green = 0.0f;
    float blue = 0.0f;
    float alpha = 1.0f;
};

// Correctly rounded steps only, so every C library gives the same bits.
double magnitude(double x, double y)
{
    auto xx = x * x;
    auto yy = y * y;
    return std::sqrt(xx + yy);
}

float unitFloat(double value)
{
    return (float) unitInterval(value);
}

UnitColour unitColour(const GradientStop& stop)
{
    return {unitFloat(stop.red),
            unitFloat(stop.green),
            unitFloat(stop.blue),
            unitFloat(stop.alpha)};
}

float mix(float from, float to, float weight)
{
    auto span = to - from;
    auto step = weight * span;
    return from + step;
}

UnitColour colourAt(const Vector<GradientStop>& stops, float t)
{
    if (t <= (float) stops.front().location)
        return unitColour(stops.front());

    for (auto i = 1; i < stops.size(); ++i)
    {
        auto from = (float) stops[i - 1].location;
        auto to = (float) stops[i].location;

        if (t > to)
            continue;

        if (to == from)
            return unitColour(stops[i]);

        auto offset = t - from;
        auto weight = offset / (to - from);
        auto a = unitColour(stops[i - 1]);
        auto b = unitColour(stops[i]);
        return {mix(a.red, b.red, weight),
                mix(a.green, b.green, weight),
                mix(a.blue, b.blue, weight),
                mix(a.alpha, b.alpha, weight)};
    }

    return unitColour(stops.back());
}

std::uint16_t fraction256(float value)
{
    auto scaled = value * 65280.0f;
    auto rounded = scaled + 0.5f;
    return (std::uint16_t) (int) rounded;
}

std::uint16_t premultiplied256(float channel, float alpha)
{
    auto product = channel * alpha;
    return fraction256(product);
}

Rgba16 premultiplied256(UnitColour colour)
{
    return {premultiplied256(colour.red, colour.alpha),
            premultiplied256(colour.green, colour.alpha),
            premultiplied256(colour.blue, colour.alpha),
            fraction256(colour.alpha)};
}

std::uint8_t ditherChannel(int value, int rank)
{
    return (std::uint8_t) ((value + 255 - rank) >> 8);
}

// Below 2^62 in 32 fractional bits, else nothing.
std::optional<std::int64_t> toCellFixed(double value)
{
    if (!(std::abs(value) < std::ldexp(1.0, 30)))
        return std::nullopt;

    return std::llround(value * (double) cellOne);
}
} // namespace

GradientRamp::GradientRamp(Vector<GradientStop> stops, int cellCount)
{
    if (stops.empty())
        stops.add({});

    for (auto& stop: stops)
        stop.location = std::isnan(stop.location)
                            ? 0.0
                            : std::clamp(stop.location, -farLocation, farLocation);

    cellCount = std::clamp(cellCount, 0, largestGradientCells);

    std::stable_sort(stops.begin(),
                     stops.end(),
                     [](const GradientStop& a, const GradientStop& b)
                     { return a.location < b.location; });

    auto atStart =
        std::find_if(stops.rbegin(),
                     stops.rend(),
                     [](const GradientStop& stop) { return stop.location <= 0.0; });
    colours.add(premultiplied256(
        unitColour(atStart == stops.rend() ? stops.front() : *atStart)));

    for (auto cell = 0; cell < cellCount; ++cell)
    {
        auto t = (float) ((cell + 0.5) / cellCount);
        colours.add(premultiplied256(colourAt(stops, t)));
    }

    colours.add(premultiplied256(unitColour(stops.back())));
}

int GradientRamp::cellCountFor(double length)
{
    auto cells = 16.0 * std::ceil((length + 2.0) / 16.0) - 2.0;

    if (!(cells <= largestGradientCells))
        return largestGradientCells + 1;

    return 16 * (int) std::ceil((std::max(length, -2.0) + 2.0) / 16.0) - 2;
}

Rgba16 GradientRamp::at(int cell) const
{
    return colours[std::clamp(cell + 1, 0, (int) colours.size() - 1)];
}

bool isDrawable(const Vector<GradientStop>& stops)
{
    if (stops.empty())
        return false;

    return std::all_of(stops.begin(),
                       stops.end(),
                       [](const GradientStop& stop)
                       { return stop.location >= 0.0 && stop.location <= 1.0; });
}

int ditherRank(int column, int row)
{
    return ditherRanks[row & 15][column & 15];
}

Rgba8 dither(Rgba16 colour, int column, int row)
{
    auto rank = ditherRank(column, row);
    return {ditherChannel(colour.r, rank),
            ditherChannel(colour.g, rank),
            ditherChannel(colour.b, rank),
            ditherChannel(colour.a, rank)};
}

LinearField::LinearField(Point start, Point end, const Transform& transform)
{
    auto dx = end.x - start.x;
    auto dy = end.y - start.y;

    if (dx == 0.0 && dy == 0.0)
        dx = 1.0;

    auto lengthSquared = dx * dx + dy * dy;
    auto determinant = transform.a * transform.d - transform.b * transform.c;

    if (!(lengthSquared > 0.0) || determinant == 0.0)
        return;

    auto userX = dx / lengthSquared;
    auto userY = dy / lengthSquared;
    perX = (transform.d * userX - transform.b * userY) / determinant;
    perY = (-transform.c * userX + transform.a * userY) / determinant;

    auto origin = transform.apply(start);
    atZero = -(origin.x * perX + origin.y * perY);
    span = magnitude(transform.a * dx + transform.c * dy,
                     transform.b * dx + transform.d * dy);
}

namespace
{
constexpr auto cellTolerance = 1.0 / (1 << 20);

std::optional<Transform> inverted(const Transform& m)
{
    auto determinant = m.a * m.d - m.b * m.c;

    if (determinant == 0.0 || !std::isfinite(determinant))
        return std::nullopt;

    auto a = m.d / determinant;
    auto b = -m.b / determinant;
    auto c = -m.c / determinant;
    auto d = m.a / determinant;
    return Transform {a, b, c, d, -(a * m.tx + c * m.ty), -(b * m.tx + d * m.ty)};
}

bool allowed(double t, GradientExtent extent)
{
    if (t < -cellTolerance)
        return extent.beforeStart;

    if (t >= 1.0 - cellTolerance)
        return extent.afterEnd;

    return true;
}
} // namespace

Vector<Point> linearBoundingShape(Point start,
                                  Point end,
                                  const Transform& transform,
                                  const Vector<Point>& area)
{
    auto toUser = inverted(transform);
    auto axis = Point {end.x - start.x, end.y - start.y};

    if (axis.x == 0.0 && axis.y == 0.0)
        axis.x = 1.0;

    auto length = magnitude(axis.x, axis.y);

    if (!toUser || area.empty() || !(length > 0.0))
        return {};

    auto along = Point {axis.x / length, axis.y / length};
    auto side = Point {-along.y, along.x};
    auto lowSide = HUGE_VAL;
    auto highSide = -HUGE_VAL;

    for (const auto& corner: area)
    {
        auto user = toUser->apply(corner);
        auto across = (user.x - start.x) * side.x + (user.y - start.y) * side.y;
        lowSide = std::min(lowSide, across);
        highSide = std::max(highSide, across);
    }

    auto corners = Vector<Point> {};

    for (auto [a, s]: {std::pair {0.0, lowSide},
                       {length, lowSide},
                       {length, highSide},
                       {0.0, highSide}})
        corners.add(transform.apply({start.x + a * along.x + s * side.x,
                                     start.y + a * along.y + s * side.y}));

    return corners;
}

GradientSample sampleOf(double t, int cellCount)
{
    using Place = GradientSample::Place;

    auto position = t * cellCount;

    if (std::isnan(position) || position < -cellTolerance)
        return {Place::beforeStart, -1};

    if (position >= cellCount - cellTolerance)
        return {Place::afterEnd, cellCount};

    auto shrunk = position - t / 256.0;
    auto cell = (int) std::ceil(shrunk - cellTolerance) - 1;
    return {Place::inside, std::max(cell, -1)};
}

RadialField::RadialField(Point startCentre,
                         double startRadius,
                         Point endCentreToUse,
                         double endRadiusToUse,
                         const Transform& transform)
    : centre(startCentre)
    , radius(startRadius)
    , endCentre(endCentreToUse)
    , endRadius(endRadiusToUse)
    , toDevice(transform)
{
    auto inverse = inverted(transform);

    if (!inverse || startRadius < 0.0 || endRadius < 0.0)
        return;

    toUser = *inverse;
    centreStep = {endCentre.x - centre.x, endCentre.y - centre.y};
    radiusStep = endRadius - radius;
    quadratic = centreStep.x * centreStep.x + centreStep.y * centreStep.y
                - radiusStep * radiusStep;

    auto distance = magnitude(centreStep.x, centreStep.y);
    auto direction = distance > 0.0
                         ? Point {centreStep.x / distance, centreStep.y / distance}
                         : Point {1.0, 0.0};
    auto stretch = magnitude(transform.a * direction.x + transform.c * direction.y,
                             transform.b * direction.x + transform.d * direction.y);
    span = (distance + std::abs(radiusStep)) * stretch;
    empty = !std::isfinite(span);
    fromCentre = centreStep.x == 0.0 && centreStep.y == 0.0 && radius == 0.0;
}

std::optional<double> RadialField::at(Point p, GradientExtent extent) const
{
    auto user = toUser.apply(p);
    auto dx = user.x - centre.x;
    auto dy = user.y - centre.y;
    auto b = dx * centreStep.x + dy * centreStep.y + radius * radiusStep;
    auto c = dx * dx + dy * dy - radius * radius;
    double roots[2] = {};
    auto count = 0;

    if (quadratic == 0.0)
    {
        if (b == 0.0 && c == 0.0)
            return std::nullopt;

        roots[count++] = b == 0.0 ? std::copysign(HUGE_VAL, c) : c / (2.0 * b);
    }
    else
    {
        auto discriminant = b * b - quadratic * c;

        if (discriminant < 0.0)
            return std::nullopt;

        auto root = std::sqrt(discriminant);
        roots[count++] = (b + root) / quadratic;
        roots[count++] = (b - root) / quadratic;

        if (roots[1] > roots[0])
            std::swap(roots[0], roots[1]);
    }

    for (auto i = 0; i < count; ++i)
    {
        auto radiusThere =
            radiusStep == 0.0 ? radius : radius + roots[i] * radiusStep;

        if (!std::isnan(roots[i]) && radiusThere >= 0.0 && allowed(roots[i], extent))
            return roots[i];
    }

    return std::nullopt;
}

bool RadialField::isRowPastEndCircle(double y) const
{
    auto middle = toDevice.apply(endCentre).y;
    auto reach = endRadius * magnitude(toDevice.b, toDevice.d);
    return std::abs(y - middle) > reach;
}

Vector<Point> RadialField::boundingShape(const Vector<Point>& area) const
{
    auto across = std::max(radius, endRadius);
    auto distance = magnitude(centreStep.x, centreStep.y);
    auto along = distance > 0.0
                     ? Point {centreStep.x / distance, centreStep.y / distance}
                     : Point {1.0, 0.0};
    auto side = Point {-along.y, along.x};
    auto low = -radius;
    auto high = distance + endRadius;
    auto lowSide = -across;
    auto highSide = across;

    if (quadratic < 0.0 || distance == 0.0)
    {
        auto middle = endRadius > radius ? distance : 0.0;
        low = middle - across;
        high = middle + across;
    }

    auto areaLow = Point {HUGE_VAL, HUGE_VAL};
    auto areaHigh = Point {-HUGE_VAL, -HUGE_VAL};

    for (const auto& corner: area)
    {
        auto user = toUser.apply(corner);
        auto offset = Point {user.x - centre.x, user.y - centre.y};
        auto a = offset.x * along.x + offset.y * along.y;
        auto s = offset.x * side.x + offset.y * side.y;
        areaLow = {std::min(areaLow.x, a), std::min(areaLow.y, s)};
        areaHigh = {std::max(areaHigh.x, a), std::max(areaHigh.y, s)};
    }

    if (std::max(low, areaLow.x) <= std::min(high, areaHigh.x)
        && std::max(lowSide, areaLow.y) <= std::min(highSide, areaHigh.y))
    {
        low = std::max(low, areaLow.x);
        high = std::min(high, areaHigh.x);
        lowSide = std::max(lowSide, areaLow.y);
        highSide = std::min(highSide, areaHigh.y);
    }

    auto corners = Vector<Point> {};

    for (auto [a, s]: {std::pair {low, lowSide},
                       {high, lowSide},
                       {high, highSide},
                       {low, highSide}})
        corners.add(toDevice.apply({centre.x + a * along.x + s * side.x,
                                    centre.y + a * along.y + s * side.y}));

    return corners;
}

LinearGradientCells::LinearGradientCells(const LinearField& field,
                                         int cellCount,
                                         int height)
{
    if (!(field.length() > 0.0) || !std::isfinite(field.length()))
        return;

    auto column = toCellFixed(field.perX * cellCount);
    auto row = toCellFixed(-field.perY * cellCount);
    auto origin = toCellFixed(field.at({0.5, height - 0.5}) * cellCount);

    if (!column || !row || !origin)
        return;

    cells = cellCount;
    perColumn = *column;
    perRow = *row;
    atOrigin = *origin;
}

GradientSample LinearGradientCells::at(int x, int rowFromTop) const
{
    using Place = GradientSample::Place;

    auto position = atOrigin + perColumn * x + perRow * rowFromTop;

    if (position < -tieTolerance)
        return {Place::beforeStart, -1};

    if (position >= cells * cellOne - tieTolerance)
        return {Place::afterEnd, cells};

    auto shrunk = position - position / (256 * cells);
    auto cell = (int) ((shrunk - tieTolerance) >> cellBits);
    return {Place::inside, std::max(cell, -1)};
}

namespace
{
constexpr auto planeBits = 40;
constexpr auto valueBits = 24;
constexpr auto valueOne = std::int64_t {1} << valueBits;
constexpr auto valueTolerance = valueOne >> 20;
constexpr auto pixelLimit = 1 << 15;
constexpr auto cellLimit = 1 << 22;
constexpr auto quotientLimit = std::int64_t {1} << 47;
constexpr auto slopeLimit = 64.0;
constexpr auto originLimit = 2097152.0;
constexpr auto valueLimit = 4194304.0;

struct Wide
{
    std::uint64_t high = 0;
    std::uint64_t low = 0;
};

Wide plus(Wide x, Wide y)
{
    auto low = x.low + y.low;
    return {x.high + y.high + (low < x.low ? 1u : 0u), low};
}

bool isBelow(Wide x, Wide y)
{
    return x.high < y.high || (x.high == y.high && x.low < y.low);
}

Wide minus(Wide x, Wide y)
{
    return {x.high - y.high - (x.low < y.low ? 1u : 0u), x.low - y.low};
}

// The low 64 bits of v >> shift.
std::uint64_t bitsFrom(Wide v, int shift)
{
    if (shift == 0)
        return v.low;

    if (shift >= 64)
        return v.high >> (shift - 64);

    return (v.low >> shift) | (v.high << (64 - shift));
}

std::uint64_t magnitudeOf(std::int64_t v)
{
    return v < 0 ? 0 - (std::uint64_t) v : (std::uint64_t) v;
}

// v^2 for |v| < 2^62, from 32-bit by 32-bit products.
Wide square(std::int64_t v)
{
    auto size = magnitudeOf(v);
    auto high = size >> 32;
    auto low = size & 0xffffffffu;
    auto middle = 2 * high * low;
    auto bottom = low * low;
    auto result = Wide {high * high, bottom};
    return plus(result, {middle >> 32, middle << 32});
}

struct SignedWide
{
    Wide size;
    bool negative = false;
};

SignedWide difference(Wide x, Wide y)
{
    if (isBelow(x, y))
        return {minus(y, x), true};

    return {minus(x, y), false};
}

std::optional<std::int64_t> toPlaneFixed(double value, double limit)
{
    if (!(std::abs(value) < limit))
        return std::nullopt;

    return std::llround(std::ldexp(value, planeBits));
}
} // namespace

std::uint64_t roundedSquareRoot(std::uint64_t high, std::uint64_t low)
{
    auto value = Wide {high, low};
    auto estimate = std::sqrt(std::ldexp((double) high, 64) + (double) low);
    auto root = (std::int64_t) estimate;

    while (root > 0 && isBelow(value, square(root)))
        --root;

    while (!isBelow(value, square(root + 1)))
        ++root;

    auto remainder = minus(value, square(root)).low;
    return remainder > (std::uint64_t) root ? root + 1 : root;
}

std::uint64_t
    roundedQuotient(std::uint64_t high, std::uint64_t low, std::uint64_t divisor)
{
    auto limit = (std::uint64_t) quotientLimit;
    auto remainder = bitsFrom({high, low}, 47);

    if (remainder >= divisor)
        return limit;

    auto quotient = std::uint64_t {0};

    for (auto step = 46; step >= 0; --step)
    {
        remainder = (remainder << 1) | (bitsFrom({high, low}, step) & 1u);
        quotient <<= 1;

        if (remainder >= divisor)
        {
            remainder -= divisor;
            quotient |= 1u;
        }
    }

    return 2 * remainder >= divisor ? std::min(quotient + 1, limit) : quotient;
}

std::int64_t RadialGradientCells::Affine::at(int x, int rowFromTop) const
{
    auto sum = perColumn * x + perRow * rowFromTop + atOrigin;
    auto half = std::int64_t {1} << (planeBits - valueBits - 1);
    return (sum + half) >> (planeBits - valueBits);
}

RadialGradientCells::RadialGradientCells(const RadialField& field,
                                         int cellCount,
                                         int width,
                                         int height)
{
    if (field.isEmpty() || cellCount <= 0 || cellCount >= cellLimit
        || width >= pixelLimit || height >= pixelLimit)
        return;

    const auto& m = field.toUser;
    auto perColumn = Point {m.a, m.b};
    auto perRow = Point {-m.c, -m.d};
    auto origin = m.apply({0.5, height - 0.5});
    origin = {origin.x - field.centre.x, origin.y - field.centre.y};
    auto step = field.centreStep;
    auto r0 = field.radius;
    auto dr = field.radiusStep;

    auto plane =
        [&](Point along, double offset, double factor) -> std::optional<Affine>
    {
        auto dot = [&](Point p) { return along.x * p.x + along.y * p.y; };
        auto x = toPlaneFixed(dot(perColumn) * factor, slopeLimit);
        auto y = toPlaneFixed(dot(perRow) * factor, slopeLimit);
        auto o = toPlaneFixed((dot(origin) + offset) * factor, originLimit);

        if (!x || !y || !o)
            return std::nullopt;

        auto affine = Affine {*x, *y, *o};
        auto bound = (std::int64_t) std::ldexp(valueLimit, valueBits);

        for (auto [cx, cy]: {std::pair {0, 0},
                             {width - 1, 0},
                             {0, height - 1},
                             {width - 1, height - 1}})
            if (std::abs(affine.at(cx, cy)) >= bound)
                return std::nullopt;

        return affine;
    };

    touching = field.quadratic == 0.0;
    auto b = std::optional<Affine> {};
    auto wx = std::optional<Affine> {};
    auto wy = std::optional<Affine> {};
    auto s = std::optional<Affine> {};

    if (touching)
    {
        auto reach = magnitude(step.x, step.y) + std::abs(dr);
        auto scale = reach > 0.0 ? cellCount / reach : 1.0;
        b = plane(step, r0 * dr, 2.0 * scale * scale / cellCount);
        wx = plane({1.0, 0.0}, 0.0, scale);
        wy = plane({0.0, 1.0}, 0.0, scale);
        s = plane({0.0, 0.0}, r0, scale);
    }
    else
    {
        auto scale = cellCount / field.quadratic;
        auto spread = std::abs(scale);
        b = plane(step, r0 * dr, scale);
        wx = plane({dr, 0.0}, r0 * step.x, spread);
        wy = plane({0.0, dr}, r0 * step.y, spread);
        s = plane({step.y, -step.x}, 0.0, spread);
    }

    if (!b || !wx || !wy || !s)
        return;

    middle = *b;
    spreadX = *wx;
    spreadY = *wy;
    cross = *s;

    if (dr != 0.0)
    {
        radiusSign = dr > 0.0 ? 1 : -1;
        auto limit = std::ldexp(-r0 * cellCount / dr, valueBits);
        limit = std::clamp(limit, -std::ldexp(1.0, 62), std::ldexp(1.0, 62));
        radiusLimit =
            (std::int64_t) (radiusSign > 0 ? std::ceil(limit) : std::floor(limit));
    }

    cells = cellCount;
}

std::optional<GradientSample>
    RadialGradientCells::at(int x, int rowFromTop, GradientExtent extent) const
{
    using Place = GradientSample::Place;

    auto sides = difference(
        plus(square(spreadX.at(x, rowFromTop)), square(spreadY.at(x, rowFromTop))),
        square(cross.at(x, rowFromTop)));
    auto b = middle.at(x, rowFromTop);
    std::int64_t positions[2] = {};
    auto count = 0;

    if (touching)
    {
        auto isZero = sides.size.high == 0 && sides.size.low == 0;

        if (b == 0 && isZero)
            return std::nullopt;

        auto size = b == 0 ? quotientLimit
                           : (std::int64_t) roundedQuotient(
                                 sides.size.high, sides.size.low, magnitudeOf(b));
        positions[count++] = sides.negative != (b < 0) ? -size : size;
    }
    else
    {
        if (sides.negative)
            return std::nullopt;

        auto root =
            (std::int64_t) roundedSquareRoot(sides.size.high, sides.size.low);
        positions[count++] = b + root;
        positions[count++] = b - root;
    }

    auto end = cells * valueOne;
    auto endTolerance = cells * valueTolerance;

    for (auto i = 0; i < count; ++i)
    {
        auto position = positions[i];

        if (radiusSign * (position - radiusLimit) < 0)
            continue;

        if (position < -endTolerance && !extent.beforeStart)
            continue;

        if (position >= end - endTolerance && !extent.afterEnd)
            continue;

        if (position < -valueTolerance)
            return GradientSample {Place::beforeStart, -1};

        if (position >= end - valueTolerance)
            return GradientSample {Place::afterEnd, cells};

        auto shrunk = position - position / (256 * cells);
        auto cell = (int) ((shrunk - valueTolerance - 1) >> valueBits);
        return GradientSample {Place::inside, std::max(cell, -1)};
    }

    return std::nullopt;
}

namespace
{
// a x + b y + c >= 0.
struct HalfPlane
{
    double a = 0.0;
    double b = 0.0;
    double c = 0.0;

    double at(Point p) const { return a * p.x + b * p.y + c; }
};

Vector<Point> clipped(const Vector<Point>& polygon, const HalfPlane& plane)
{
    auto result = Vector<Point> {};

    for (auto i = 0; i < polygon.size(); ++i)
    {
        auto from = polygon[i];
        auto to = polygon[(i + 1) % polygon.size()];
        auto fromSide = plane.at(from);
        auto toSide = plane.at(to);

        if (fromSide >= 0.0)
            result.add(from);

        if ((fromSide >= 0.0) != (toSide >= 0.0))
        {
            auto weight = fromSide / (fromSide - toSide);
            result.add({from.x + (to.x - from.x) * weight,
                        from.y + (to.y - from.y) * weight});
        }
    }

    return result;
}

// The corners of a pixel box in the bitmap's coordinates, y upwards.
Vector<Point> cornersOf(const PixelBox& box, int height)
{
    auto top = (double) (height - box.top);
    auto bottom = (double) (height - box.bottom);
    return {{(double) box.left, bottom},
            {(double) box.right, bottom},
            {(double) box.right, top},
            {(double) box.left, top}};
}

// The top-left pixel of the box around the covered pixels and the band where
// the gradient draws.
std::optional<std::array<int, 2>>
    tileOrigin(const PixelBox& box, const Vector<HalfPlane>& band, int height)
{
    auto polygon = cornersOf(box, height);

    for (const auto& plane: band)
        polygon = clipped(polygon, plane);

    if (polygon.empty())
        return std::nullopt;

    auto left = polygon[0].x;
    auto highest = polygon[0].y;

    for (const auto& p: polygon)
    {
        if (!(std::abs(p.x) < farthestCorner) || !(std::abs(p.y) < farthestCorner))
            return std::nullopt;

        left = std::min(left, p.x);
        highest = std::max(highest, p.y);
    }

    constexpr auto snap = 1.0 / 256.0;
    return std::array {(int) std::floor(left + snap),
                       height - (int) std::ceil(highest - snap)};
}

Vector<HalfPlane> boxAround(const Vector<Point>& shape)
{
    if (shape.empty())
        return {};

    auto low = shape[0];
    auto high = shape[0];

    for (const auto& p: shape)
    {
        low = {std::min(low.x, p.x), std::min(low.y, p.y)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y)};
    }

    return {{1.0, 0.0, -low.x},
            {-1.0, 0.0, high.x},
            {0.0, 1.0, -low.y},
            {0.0, -1.0, high.y}};
}
} // namespace

std::optional<PixelBox> coveredPixels(const Mask& coverage)
{
    auto box = PixelBox {coverage.width, coverage.height, 0, 0};

    for (auto row = 0; row < coverage.height; ++row)
        for (auto x = 0; x < coverage.width; ++x)
            if (coverage.at(x, row) != 0)
            {
                box.left = std::min(box.left, x);
                box.top = std::min(box.top, row);
                box.right = std::max(box.right, x + 1);
                box.bottom = std::max(box.bottom, row + 1);
            }

    if (box.right <= box.left)
        return std::nullopt;

    return box;
}

int columnOfConstantRows(int x)
{
    constexpr int stepWithinFour[] = {0, 1, 1, 2};
    return (x >> 2) + stepWithinFour[x & 3];
}

int LinearGradientPlan::tileColumn(int x) const
{
    return cells.isConstantAlongRows() ? columnOfConstantRows(x) : x;
}

std::optional<LinearGradientPlan>
    planLinearGradient(const Vector<GradientStop>& stops,
                       Point start,
                       Point end,
                       GradientExtent extent,
                       const Transform& transform,
                       const PixelBox& covered,
                       int height)
{
    if (!isDrawable(stops) || !isFinite(start) || !isFinite(end)
        || !isFinite(transform))
        return std::nullopt;

    auto field = LinearField {start, end, transform};
    auto cellCount = GradientRamp::cellCountFor(field.length());

    if (cellCount > largestGradientCells)
        return std::nullopt;

    auto ramp = GradientRamp {stops, cellCount};
    auto cells = LinearGradientCells {field, ramp.getCellCount(), height};

    if (cells.isEmpty())
        return std::nullopt;

    auto reach = std::abs((double) cells.getAtOrigin())
                 + std::abs((double) cells.getPerColumn()) * (covered.right - 1)
                 + std::abs((double) cells.getPerRow()) * (covered.bottom - 1);

    if (!(reach < linearPositionLimit))
        return std::nullopt;

    auto band = Vector<HalfPlane> {};

    if (!extent.beforeStart && !extent.afterEnd)
        band = boxAround(
            linearBoundingShape(start, end, transform, cornersOf(covered, height)));

    auto origin = tileOrigin(covered, band, height);

    if (!origin)
        return std::nullopt;

    return LinearGradientPlan {std::move(ramp), cells, *origin};
}

int RadialGradientPlan::tileColumn(int x, int rowFromTop, int height) const
{
    if (!halvesColumns)
        return x;

    if (field.isSinglePoint() || field.isRowPastEndCircle(height - rowFromTop - 0.5))
        return columnOfConstantRows(x);

    return (x + 1) >> 1;
}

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
                       int height)
{
    if (!isFinite(startCentre) || !isFinite(endCentre) || !std::isfinite(startRadius)
        || !std::isfinite(endRadius) || !isFinite(transform))
        return std::nullopt;

    auto field =
        RadialField {startCentre, startRadius, endCentre, endRadius, transform};
    auto cellCount = GradientRamp::cellCountFor(field.length());

    if (field.isEmpty() || !isDrawable(stops) || cellCount > largestGradientCells)
        return std::nullopt;

    auto ramp = GradientRamp {stops, cellCount};
    auto band = Vector<HalfPlane> {};

    if (!extent.beforeStart && !extent.afterEnd)
        band = boxAround(field.boundingShape(cornersOf(covered, height)));

    auto origin = tileOrigin(covered, band, height);

    if (!origin)
        return std::nullopt;

    auto cells = RadialGradientCells {field, ramp.getCellCount(), width, height};
    auto halves = field.growsFromItsCentre() && transform.b == 0.0;
    return RadialGradientPlan {field, std::move(ramp), cells, *origin, halves};
}
} // namespace eacp::Canvas
