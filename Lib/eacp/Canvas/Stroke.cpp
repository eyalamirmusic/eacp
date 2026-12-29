#include "Stroke.h"
#include "Rasterizer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace eacp::Canvas
{
namespace
{
constexpr auto noJoinBelow = 0.1;
const auto bevelBelow = std::sqrt(0.05);
constexpr auto zeroDashLength = 1.0 / 65536.0;
constexpr auto dashMeasureFlatness = 0.3625;
constexpr auto maxMeasureDepth = 16;
constexpr auto offsetTolerance = 0.1;
constexpr auto maxOffsetDepth = 8;
constexpr auto reversalTolerance = 1e-9;
constexpr auto degenerateLength = 1e-4;
constexpr auto cuspTolerance = 1e-9;

// CGContextSetMiterLimit: NaN miters every join, as an infinite limit does; a
// negative limit bevels every join, as 0 does.
double miterLimitOf(const StrokeStyle& style)
{
    if (std::isnan(style.miterLimit))
        return HUGE_VAL;

    return std::max(style.miterLimit, 0.0);
}

Point operator+(Point a, Point b)
{
    return {a.x + b.x, a.y + b.y};
}

Point operator-(Point a, Point b)
{
    return {a.x - b.x, a.y - b.y};
}

Point operator-(Point a)
{
    return {-a.x, -a.y};
}

Point operator*(Point a, double s)
{
    return {a.x * s, a.y * s};
}

bool operator==(Point a, Point b)
{
    return a.x == b.x && a.y == b.y;
}

double dot(Point a, Point b)
{
    return a.x * b.x + a.y * b.y;
}

double cross(Point a, Point b)
{
    return a.x * b.y - a.y * b.x;
}

double length(Point a)
{
    return std::sqrt(a.x * a.x + a.y * a.y);
}

Point unit(Point a)
{
    auto l = length(a);
    return l == 0.0 ? Point {} : a * (1.0 / l);
}

Point leftOf(Point a)
{
    return {-a.y, a.x};
}

Point lerp(Point a, Point b, double t)
{
    return a + (b - a) * t;
}

using Cubic = std::array<Point, 4>;

struct Segment
{
    bool isLine = true;
    Cubic p {};
};

struct Subpath
{
    Vector<Segment> segments;
    Point start;
    Point dotDirection;
    bool closed = false;
    bool drawn = false;
};

Segment lineSegment(Point from, Point to)
{
    return {true, {from, from, to, to}};
}

Cubic elevate(Point p0, Point control, Point end)
{
    return {p0, lerp(p0, control, 2.0 / 3.0), lerp(end, control, 2.0 / 3.0), end};
}

bool isPoint(const Cubic& c)
{
    return c[0] == c[1] && c[0] == c[2] && c[0] == c[3];
}

Point startTangent(const Segment& s);

double extent(const Segment& s)
{
    return std::max(
        {length(s.p[1] - s.p[0]), length(s.p[2] - s.p[0]), length(s.p[3] - s.p[0])});
}

Vector<Subpath> subpathsOf(const Path& path)
{
    auto subpaths = Vector<Subpath> {};
    auto current = Point {};

    auto add = [&](const Segment& segment)
    {
        auto& subpath = subpaths.back();
        subpath.drawn = true;
        current = segment.p[3];

        if (isPoint(segment.p))
            return;

        if (extent(segment) >= degenerateLength)
            subpath.segments.add(segment);
        else if (subpath.dotDirection == Point {})
            subpath.dotDirection = unit(startTangent(segment));
    };

    for (const auto& element: path.getElements())
    {
        const auto& p = element.points;

        switch (element.verb)
        {
            case Verb::move:
                subpaths.create().start = p[0];
                current = p[0];
                break;
            case Verb::line:
                add(lineSegment(current, p[0]));
                break;
            case Verb::quad:
                add({false, elevate(current, p[0], p[1])});
                break;
            case Verb::cubic:
                add({false, {current, p[0], p[1], p[2]}});
                break;
            case Verb::close:
                add(lineSegment(current, subpaths.back().start));
                subpaths.back().closed = true;
                break;
        }
    }

    return subpaths;
}

Point startTangent(const Segment& s)
{
    for (auto i = 1; i < 4; ++i)
        if (!(s.p[i] == s.p[0]))
            return s.p[i] - s.p[0];

    return {};
}

Point endTangent(const Segment& s)
{
    for (auto i = 2; i >= 0; --i)
        if (!(s.p[i] == s.p[3]))
            return s.p[3] - s.p[i];

    return {};
}

Segment reversed(const Segment& s)
{
    return {s.isLine, {s.p[3], s.p[2], s.p[1], s.p[0]}};
}

Vector<Segment> reversed(const Vector<Segment>& segments)
{
    auto result = Vector<Segment> {};

    for (auto i = segments.size(); i-- > 0;)
        result.add(reversed(segments[i]));

    return result;
}

Point pointAt(const Cubic& c, double t)
{
    auto mt = 1.0 - t;
    return c[0] * (mt * mt * mt) + c[1] * (3 * mt * mt * t) + c[2] * (3 * mt * t * t)
           + c[3] * (t * t * t);
}

Point derivativeAt(const Cubic& c, double t)
{
    auto mt = 1.0 - t;
    return (c[1] - c[0]) * (3 * mt * mt) + (c[2] - c[1]) * (6 * mt * t)
           + (c[3] - c[2]) * (3 * t * t);
}

std::pair<Cubic, Cubic> splitAt(const Cubic& c, double t)
{
    auto a = lerp(c[0], c[1], t);
    auto b = lerp(c[1], c[2], t);
    auto e = lerp(c[2], c[3], t);
    auto d = lerp(a, b, t);
    auto f = lerp(b, e, t);
    auto m = lerp(d, f, t);
    return {{c[0], a, d, m}, {m, f, e, c[3]}};
}

Cubic subcurve(const Cubic& c, double from, double to)
{
    auto piece = c;

    if (to < 1.0)
        piece = splitAt(piece, to).first;

    if (from > 0.0)
        piece = splitAt(piece, from / to).second;

    return piece;
}

// The parameters in (0, 1) where x'' or y'' changes sign, in order.
Vector<double> secondDerivativeRoots(const Cubic& c)
{
    auto b = c[2] - c[1] * 2.0 + c[0];
    auto a = c[3] - c[2] * 3.0 + c[1] * 3.0 - c[0];
    auto roots = Vector<double> {};

    for (auto [bi, ai]: {std::pair {b.x, a.x}, std::pair {b.y, a.y}})
        if (ai != 0.0)
            if (auto t = -bi / ai; t > 0.0 && t < 1.0)
                roots.add(t);

    std::sort(roots.begin(), roots.end());
    roots.erase(std::unique(roots.begin(), roots.end()), roots.end());
    return roots;
}

class OutlineBuilder
{
public:
    OutlineBuilder(Path& outToUse, const StrokeStyle& styleToUse)
        : out(outToUse)
        , style(styleToUse)
        , halfWidth(styleToUse.width / 2)
    {
    }

    void stroke(const Subpath& subpath)
    {
        const auto& segments = subpath.segments;

        if (segments.empty())
        {
            if (subpath.drawn)
                drawDot(subpath.start, subpath.dotDirection);

            return;
        }

        auto start = segments[0].p[0];
        auto startNormal = normalAt(startTangent(segments[0]));
        auto back = reversed(segments);
        firstPass = true;
        out.moveTo(start + startNormal);
        side(segments, subpath.closed);
        firstPass = false;

        if (!subpath.closed)
        {
            cap(segments.back().p[3], unit(endTangent(segments.back())));
            side(back, false);
            cap(start, unit(endTangent(back.back())));
            out.close();
            return;
        }

        out.close();
        auto returnNormal = normalAt(startTangent(back[0]));

        if (length(returnNormal + startNormal) < noJoinBelow)
            out.moveTo(start + returnNormal);
        else
        {
            out.moveTo(start - startNormal);
            join(start, back.back(), back[0]);
        }

        side(back, false);
        out.close();
    }

    // One closed butt-ended contour for each curve segment, without joins.
    void strokeCurvesApart(const Subpath& subpath)
    {
        for (const auto& segment: subpath.segments)
        {
            if (segment.isLine)
                continue;

            auto back = reversed(segment);
            out.moveTo(segment.p[0] + normalAt(startTangent(segment)));
            offset(segment);
            cap(segment.p[3], unit(endTangent(segment)), LineCap::butt);
            offset(back);
            cap(segment.p[0], unit(endTangent(back)), LineCap::butt);
            out.close();
        }
    }

private:
    Point normalAt(Point tangent) const { return leftOf(unit(tangent)) * halfWidth; }

    void side(const Vector<Segment>& segments, bool closing)
    {
        for (auto i = 0; i < segments.size(); ++i)
        {
            if (i > 0)
                join(segments[i].p[0], segments[i - 1], segments[i]);

            offset(segments[i]);
        }

        if (closing)
            join(segments[0].p[0], segments.back(), segments[0]);
    }

    void join(Point centre, const Segment& before, const Segment& after)
    {
        auto from = unit(endTangent(before));
        auto to = unit(startTangent(after));
        auto shortest = std::min(length(before.p[3] - before.p[0]),
                                 length(after.p[3] - after.p[0]));
        auto n0 = leftOf(from) * halfWidth;
        auto n1 = leftOf(to) * halfWidth;
        auto separation = length(n1 - n0);

        if (separation < noJoinBelow)
            return;

        auto end = centre + n1;
        auto cosTurn = dot(from, to);
        auto reverses = 1.0 + cosTurn < reversalTolerance;
        auto inner = reverses ? firstPass : cross(from, to) > 0.0;

        if (inner && shortest < halfWidth)
            out.lineTo(centre);

        if (inner || separation < bevelBelow || style.join == LineJoin::bevel)
        {
            out.lineTo(end);
            return;
        }

        joinOuter(centre, from, to, n0, n1, end, cosTurn);
    }

    void joinOuter(Point centre,
                   Point from,
                   Point to,
                   Point n0,
                   Point n1,
                   Point end,
                   double cosTurn)
    {
        if (style.join == LineJoin::miter)
        {
            auto limit = miterLimitOf(style);

            if (limit * limit * (1.0 + cosTurn) >= 2.0)
                out.lineTo(centre + (n0 + n1) * (1.0 / (1.0 + cosTurn)));

            out.lineTo(end);
            return;
        }

        auto turn = halfTurn(cross(from, to), dot(from, to));
        auto clockwise =
            turn.sine > 0.0
            || (turn.sine == 0.0 && !std::signbit(turn.sine) && dot(from, to) < 0.0);
        auto tangent = clockwise ? -(1.0 + turn.cosine) / turn.sine
                                 : turn.sine / (1.0 + turn.cosine);
        arc(centre, leftOf(from), leftOf(to), tangent);
    }

    // From centre + from * halfWidth to centre + to * halfWidth, for unit vectors.
    void arc(Point centre, Point from, Point to)
    {
        auto turn = halfTurn(cross(from, to), dot(from, to));
        arc(centre, from, to, turn.sine / (1.0 + turn.cosine));
    }

    struct HalfTurn
    {
        double sine, cosine;
    };

    // The sine and cosine of half of atan2(s, c), from square roots alone: unlike
    // atan2 and tan, every C library rounds them alike.
    static HalfTurn halfTurn(double s, double c)
    {
        auto r = std::sqrt(s * s + c * c);

        if (r == 0.0)
            return {0.0, 1.0};

        auto cosine = std::sqrt((r + c) / (2.0 * r));
        auto sine = c > 0.0 ? std::abs(s) / (2.0 * r * cosine)
                            : std::sqrt((r - c) / (2.0 * r));
        return {std::copysign(sine, s), cosine};
    }

    // `tangent` is tan of a quarter of the arc's signed angle.
    void arc(Point centre, Point from, Point to, double tangent)
    {
        auto k = 4.0 / 3.0 * tangent * halfWidth;
        auto p0 = centre + from * halfWidth;
        auto p3 = centre + to * halfWidth;
        out.cubicTo(p0 + leftOf(from) * k, p3 - leftOf(to) * k, p3);
    }

    // From end + normal to end - normal, heading along the unit `direction`.
    void cap(Point end, Point direction) { cap(end, direction, style.cap); }

    void cap(Point end, Point direction, LineCap kind)
    {
        auto normal = leftOf(direction);

        switch (kind)
        {
            case LineCap::butt:
                out.lineTo(end - normal * halfWidth);
                break;
            case LineCap::square:
            {
                auto ahead = end + direction * halfWidth;
                out.lineTo(ahead + normal * halfWidth);
                out.lineTo(ahead - normal * halfWidth);
                out.lineTo(end - normal * halfWidth);
                break;
            }
            case LineCap::round:
                arc(end, normal, direction);
                arc(end, direction, -normal);
                break;
        }
    }

    void drawDot(Point centre, Point direction)
    {
        auto d = direction == Point {} ? Point {std::sqrt(0.5), std::sqrt(0.5)}
                                       : direction;
        auto n = leftOf(d);

        if (style.cap == LineCap::round)
        {
            out.moveTo(centre + n * halfWidth);
            arc(centre, n, d);
            arc(centre, d, -n);
            arc(centre, -n, -d);
            arc(centre, -d, n);
            out.close();
        }
        else if (style.cap == LineCap::square)
        {
            out.moveTo(centre + (n - d) * halfWidth);
            out.lineTo(centre + (n + d) * halfWidth);
            out.lineTo(centre + (d - n) * halfWidth);
            out.lineTo(centre - (n + d) * halfWidth);
            out.close();
        }
    }

    void offset(const Segment& segment)
    {
        if (segment.isLine)
        {
            out.lineTo(segment.p[3] + normalAt(segment.p[3] - segment.p[0]));
            return;
        }

        auto remaining = segment.p;
        auto done = 0.0;

        for (auto t: secondDerivativeRoots(segment.p))
        {
            auto [piece, rest] = splitAt(remaining, (t - done) / (1.0 - done));
            offsetPiece(piece, 0);
            remaining = rest;
            done = t;
        }

        offsetPiece(remaining, 0);
    }

    void offsetPiece(const Cubic& piece, int depth)
    {
        auto c = piece;
        auto size = std::max(
            length(c[1] - c[0]) + length(c[2] - c[1]) + length(c[3] - c[2]), 1.0);
        auto atCusp = false;

        if (length(c[1] - c[0]) < cuspTolerance * size)
        {
            c[1] = c[0];
            atCusp = true;
        }

        if (length(c[3] - c[2]) < cuspTolerance * size)
        {
            c[2] = c[3];
            atCusp = true;
        }

        auto approximation = approximateOffset(c);

        if (depth < maxOffsetDepth && !(atCusp && size < halfWidth)
            && (!approximation || offsetError(c, *approximation) > offsetTolerance))
        {
            auto [first, second] = splitAt(c, 0.5);
            offsetPiece(first, depth + 1);
            offsetPiece(second, depth + 1);
            return;
        }

        if (!approximation)
            approximation = translatedOffset(c);

        const auto& q = *approximation;
        out.cubicTo(q[1], q[2], q[3]);
    }

    Point offsetPointAt(const Cubic& c, double t) const
    {
        return pointAt(c, t) + normalAt(derivativeAt(c, t));
    }

    Cubic translatedOffset(const Cubic& c) const
    {
        auto n0 = normalAt(startTangent({false, c}));
        auto n3 = normalAt(endTangent({false, c}));
        return {c[0] + n0, c[1] + n0, c[2] + n3, c[3] + n3};
    }

    // End points offset along their normals, control points along the end
    // tangents, scaled so the middle lands on the offset of the curve's middle.
    std::optional<Cubic> approximateOffset(const Cubic& c) const
    {
        auto segment = Segment {false, c};
        auto q0 = c[0] + normalAt(startTangent(segment));
        auto q3 = c[3] + normalAt(endTangent(segment));
        auto u = c[1] == c[0] ? (c[2] - c[0]) * 0.5 : c[1] - c[0];
        auto v = c[2] == c[3] ? (c[1] - c[3]) * 0.5 : c[2] - c[3];
        auto middleTangent = derivativeAt(c, 0.5);

        if (length(middleTangent) == 0.0)
            return std::nullopt;

        auto target = pointAt(c, 0.5) + normalAt(middleTangent);
        auto r = (target - (q0 + q3) * 0.5) * (8.0 / 3.0);
        auto determinant = cross(u, v);

        if (std::abs(determinant) <= 1e-9 * length(u) * length(v))
            return translatedOffset(c);

        auto a = cross(r, v) / determinant;
        auto b = cross(u, r) / determinant;

        if (!(a > 0.0 && b > 0.0) || !std::isfinite(a) || !std::isfinite(b))
            return std::nullopt;

        return Cubic {q0, q0 + u * a, q3 + v * b, q3};
    }

    double offsetError(const Cubic& c, const Cubic& approximation) const
    {
        auto worst = 0.0;

        for (auto t: {0.25, 0.75})
            if (length(derivativeAt(c, t)) > 0.0)
                worst = std::max(
                    worst, length(pointAt(approximation, t) - offsetPointAt(c, t)));

        return worst;
    }

    Path& out;
    const StrokeStyle& style;
    double halfWidth;
    bool firstPass = true;
};

bool isValidDash(const Vector<double>& dashes)
{
    auto total = 0.0;

    for (auto length: dashes)
    {
        if (!(length >= 0.0))
            return false;

        total += length;
    }

    return total > 0.0;
}

// Arc length along a segment, by straight pieces for curves.
class SegmentMeasure
{
public:
    explicit SegmentMeasure(const Segment& segmentToUse)
        : segment(segmentToUse)
    {
        if (segment.isLine)
        {
            total = length(segment.p[3] - segment.p[0]);
            return;
        }

        parameters.add(0.0);
        lengths.add(0.0);
        subdivide(segment.p, 0.0, 1.0, 0);
        total = lengths.back();
    }

    double getLength() const { return total; }

    double parameterAt(double distance) const
    {
        if (segment.isLine)
            return total == 0.0 ? 0.0 : distance / total;

        for (auto i = 1; i < lengths.size(); ++i)
            if (distance <= lengths[i] || i == lengths.size() - 1)
            {
                auto span = lengths[i] - lengths[i - 1];
                auto f = span == 0.0 ? 0.0 : (distance - lengths[i - 1]) / span;
                return parameters[i - 1]
                       + std::clamp(f, 0.0, 1.0)
                             * (parameters[i] - parameters[i - 1]);
            }

        return 1.0;
    }

    Point pointAt(double distance) const
    {
        if (segment.isLine)
            return lerp(segment.p[0], segment.p[3], parameterAt(distance));

        return Canvas::pointAt(segment.p, parameterAt(distance));
    }

    Point directionAt(double distance) const
    {
        if (segment.isLine)
            return unit(segment.p[3] - segment.p[0]);

        auto tangent = derivativeAt(segment.p, parameterAt(distance));
        return length(tangent) == 0.0 ? unit(startTangent(segment)) : unit(tangent);
    }

    // The piece between two distances, drawn from the current point.
    void appendPiece(Path& out, double from, double to) const
    {
        if (segment.isLine)
        {
            out.lineTo(pointAt(to));
            return;
        }

        auto piece = subcurve(segment.p, parameterAt(from), parameterAt(to));
        out.cubicTo(piece[1], piece[2], piece[3]);
    }

private:
    void subdivide(const Cubic& c, double from, double to, int depth)
    {
        auto a = c[0] - c[1] * 2.0 + c[2];
        auto b = c[1] - c[2] * 2.0 + c[3];

        if (depth >= maxMeasureDepth
            || std::max(length(a), length(b)) <= dashMeasureFlatness)
        {
            parameters.add(to);
            lengths.add(lengths.back() + length(c[3] - c[0]));
            return;
        }

        auto [first, second] = splitAt(c, 0.5);
        auto middle = (from + to) / 2;
        subdivide(first, from, middle, depth + 1);
        subdivide(second, middle, to, depth + 1);
    }

    Segment segment;
    Vector<double> parameters;
    Vector<double> lengths;
    double total = 0.0;
};

class Dasher
{
public:
    Dasher(Path& outToUse, const Vector<double>& dashes, double phase)
        : out(outToUse)
    {
        pattern = dashes;

        if (pattern.size() % 2 == 1)
            for (auto i = 0; i < dashes.size(); ++i)
                pattern.add(dashes[i]);

        for (auto length: pattern)
            total += length;

        // An infinite pattern starts a negative phase at its start.
        startPhase =
            std::isinf(total) ? std::max(phase, 0.0) : std::fmod(phase, total);

        if (startPhase < 0.0)
            startPhase += total;
    }

    // About how many dashes a length takes, NaN for an infinite length along
    // an infinite pattern.
    double dashesAlong(double length) const
    {
        return length / total * (double) pattern.size();
    }

    void dash(const Vector<SegmentMeasure>& measures)
    {
        index = 0;
        auto phase = startPhase;

        while (phase > 0.0 && phase >= pattern[index])
        {
            phase -= pattern[index];
            index = (index + 1) % pattern.size();
        }

        remaining = pattern[index] - phase;
        inDash = false;

        for (const auto& measure: measures)
            dashSegment(measure);
    }

private:
    bool isOn() const { return index % 2 == 0; }

    void dashSegment(const SegmentMeasure& measure)
    {
        auto length = measure.getLength();
        auto position = 0.0;

        while (true)
        {
            auto left = length - position;

            if (remaining >= left)
            {
                if (isOn() && left > 0.0)
                    draw(measure, position, length);

                remaining -= left;
                return;
            }

            auto end = position + remaining;

            if (isOn() && remaining > 0.0)
                draw(measure, position, end);
            else if (isOn())
            {
                auto at = measure.pointAt(position);

                if (!inDash)
                    out.moveTo(at);

                out.lineTo(at + measure.directionAt(position) * zeroDashLength);
            }

            inDash = false;
            position = end;
            index = (index + 1) % pattern.size();
            remaining = pattern[index];
        }
    }

    void draw(const SegmentMeasure& measure, double from, double to)
    {
        if (!inDash)
            out.moveTo(measure.pointAt(from));

        inDash = true;
        measure.appendPiece(out, from, to);
    }

    Path& out;
    Vector<double> pattern;
    double total = 0.0;
    double startPhase = 0.0;
    int index = 0;
    double remaining = 0.0;
    bool inDash = false;
};

// The runs of straight segments of each subpath, a curve ending a run.
Vector<Polyline> polylinesOf(const Vector<Subpath>& subpaths)
{
    auto lines = Vector<Polyline> {};

    for (const auto& subpath: subpaths)
    {
        auto line = Polyline {};

        auto finish = [&]
        {
            if (line.size() > 1)
                lines.add(std::move(line));

            line = {};
        };

        for (const auto& segment: subpath.segments)
        {
            if (!segment.isLine)
            {
                finish();
                continue;
            }

            if (line.size() == 0 || !(line.back() == segment.p[0]))
            {
                finish();
                line.add(segment.p[0]);
            }

            line.add(segment.p[3]);
        }

        finish();
    }

    return lines;
}

double lengthOf(const Path& path)
{
    auto total = 0.0;

    for (const auto& subpath: subpathsOf(path))
        for (const auto& segment: subpath.segments)
            total += SegmentMeasure {segment}.getLength();

    return total;
}

// CGContextStrokePath strokes a wide line solid when its dash lengths add up
// to less than a pixel along it: the device length over the user length, for
// a transform other than a similarity.
bool dashesFinerThanAPixel(const StrokeStyle& style,
                           const Path& path,
                           const Transform& transform)
{
    auto sum = 0.0;

    for (auto length: style.dashes)
        sum += length;

    if (auto scale = transform.similarityScale(); scale > 0.0)
        return sum * scale < 1.0;

    // Between the smallest and largest stretch, |det| / norm and the norm,
    // the path need not be measured.
    const auto& m = transform;
    auto norm = std::sqrt(m.a * m.a + m.b * m.b + m.c * m.c + m.d * m.d);
    auto smallest = norm > 0.0 ? std::abs(m.a * m.d - m.b * m.c) / norm : 0.0;

    if (sum * norm < 1.0)
        return true;

    if (!(sum * smallest < 1.0))
        return false;

    auto userLength = lengthOf(path);
    auto scale =
        userLength > 0.0 ? lengthOf(transformed(path, transform)) / userLength : 0.0;
    return sum * scale < 1.0;
}
} // namespace

Path dashPath(const Path& path, const Vector<double>& dashes, double phase)
{
    if (!isFinite(path))
        return {};

    if (!isValidDash(dashes) || !std::isfinite(phase))
        return path;

    auto subpaths = subpathsOf(path);
    auto measures = Vector<Vector<SegmentMeasure>> {};
    auto length = 0.0;

    for (const auto& subpath: subpaths)
    {
        auto& subpathMeasures = measures.create();

        for (const auto& segment: subpath.segments)
        {
            subpathMeasures.add(SegmentMeasure {segment});
            length += subpathMeasures.back().getLength();
        }
    }

    auto out = Path {};
    auto dasher = Dasher {out, dashes, phase};

    if (!(dasher.dashesAlong(length) <= largestDashCount))
        return path;

    for (const auto& subpathMeasures: measures)
        dasher.dash(subpathMeasures);

    return out;
}

Path strokeOutline(const Path& path, const StrokeStyle& style)
{
    if (!isFinite(path))
        return {};

    auto source = isValidDash(style.dashes)
                      ? dashPath(path, style.dashes, style.dashPhase)
                      : path;
    auto out = Path {};
    auto builder = OutlineBuilder {out, style};

    for (const auto& subpath: subpathsOf(source))
        builder.stroke(subpath);

    return out;
}

std::optional<DeviceStroke> deviceStroke(const Path& path,
                                         const StrokeStyle& style,
                                         const Transform& transform)
{
    if (!(style.width > 0.0) || !std::isfinite(style.width) || !isFinite(path)
        || !isFinite(transform))
        return std::nullopt;

    auto scale = transform.similarityScale();
    auto deviceWidth = style.width * scale;

    if (scale > 0.0 && deviceWidth <= 1.0)
    {
        auto source = isValidDash(style.dashes)
                          ? dashPath(path, style.dashes, style.dashPhase)
                          : path;
        auto inDevice = transformed(source, transform);

        if (!isFinite(inDevice))
            return std::nullopt;

        auto onePixel = style;
        onePixel.width = 1.0 / scale;
        auto ribbons = Path {};
        auto builder = OutlineBuilder {ribbons, onePixel};

        for (const auto& subpath: subpathsOf(source))
            builder.strokeCurvesApart(subpath);

        auto device = DeviceStroke {};
        device.thin = true;
        device.hairlines = polylinesOf(subpathsOf(inDevice));
        device.curveRibbons = transformed(ribbons, transform);
        device.hairlineWidth = deviceWidth;
        device.capExtension = style.cap == LineCap::butt ? 0.0 : deviceWidth / 2.0;
        return device;
    }

    auto wide = style;

    if (isValidDash(style.dashes) && dashesFinerThanAPixel(style, path, transform))
        wide.dashes.clear();

    auto device = DeviceStroke {};
    device.outline = transformed(strokeOutline(path, wide), transform);
    return device;
}

Mask strokeCoverage(const DeviceStroke& stroke, int width, int height)
{
    if (!stroke.thin)
        return rasterize(stroke.outline, FillRule::nonZero, width, height);

    auto hairlines = hairlineStroke(
        stroke.hairlines, stroke.hairlineWidth, stroke.capExtension, width, height);
    auto result = hairlineCoverage(hairlines, width, height);

    if (stroke.curveRibbons.isEmpty())
        return result;

    auto sum = std::vector<int>(result.pixels.size(), 0);
    auto contour = Path {};

    auto addContour = [&]
    {
        if (contour.isEmpty())
            return;

        auto coverage = rasterize(contour, FillRule::nonZero, width, height);

        for (auto i = std::size_t {0}; i < sum.size(); ++i)
            sum[i] += coverage.pixels[i];

        contour.clear();
    };

    for (const auto& element: stroke.curveRibbons.getElements())
    {
        const auto& p = element.points;

        switch (element.verb)
        {
            case Verb::move:
                addContour();
                contour.moveTo(p[0]);
                break;
            case Verb::line:
                contour.lineTo(p[0]);
                break;
            case Verb::quad:
                contour.quadTo(p[0], p[1]);
                break;
            case Verb::cubic:
                contour.cubicTo(p[0], p[1], p[2]);
                break;
            case Verb::close:
                contour.close();
                break;
        }
    }

    addContour();

    for (auto i = std::size_t {0}; i < sum.size(); ++i)
    {
        auto ribbon = hairlines.widthTable[(std::size_t) std::min(sum[i], 255)];
        result.pixels[i] = (std::uint8_t) std::min(255, result.pixels[i] + ribbon);
    }

    return result;
}

UnfinishedMask beginStrokeCoverage(const DeviceStroke& stroke, int width, int height)
{
    if (stroke.thin)
        return {.mask = strokeCoverage(stroke, width, height)};

    return beginRasterize(stroke.outline, FillRule::nonZero, width, height);
}
} // namespace eacp::Canvas
