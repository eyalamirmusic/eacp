#include "CoverageProbe.h"

#include <eacp/Core/Utils/Environment.h>

#include <NanoTest/NanoTest.h>

#include <algorithm>
#include <cmath>
#include <string>

// What the kernel computes, against what the same arithmetic gives when nothing
// is binned at all.
//
// PathRasterizer bins segments into tiles and hands each thread its own tile's
// list plus one number for everything left of it. That is a rewrite of which
// segments a pixel sees, not of what a segment contributes, so the answer must
// not move - and the ways it can move are all silent. A tile short of a segment
// loses a sliver of an edge. A backdrop off by one winding turns a region inside
// out, and under the non-zero rule saturation hides it. Neither shows up as a
// crash and both are a few pixels wide.
//
// So the reference here walks every segment for every pixel, the way the kernel
// did before binning, and the two are compared pixel by pixel. It is deliberately
// the slow obvious loop: it is the definition the binned version has to meet.

using namespace nano;
using namespace eacp;
using namespace eacp::GPUWidgets;
using eacp::GPUWidgets::probe::rasterize;

namespace
{
using Graphics::Point;
using Graphics::Rect;

// The mask is an 8-bit texture and the two sides sum a pixel's segments in a
// different order, so exact equality is not on offer. A step and a half of an
// 8-bit channel is: anything structurally wrong with the binning is a whole edge
// or a whole region out, which is orders of magnitude above this.
constexpr auto tolerance = 1.5f / 255.f;

// ---------------------------------------------------------------- reference

// The segments a fill sees: every sub-path closed, horizontal ones dropped,
// scaled into the coverage rect's own pixel space. Written out again here rather
// than borrowed from the rasterizer, because a reference that shares code with
// what it checks checks nothing.
Vector<float> referenceSegments(const Path& path, float scale, const Rect& covered)
{
    auto left = covered.x * scale;
    auto top = covered.y * scale;
    auto segments = Vector<float> {};

    for (const auto& sub: path.getSubPaths())
    {
        const auto& points = sub.points;

        if (points.size() < 2)
            continue;

        for (auto i = 0; i < points.size(); ++i)
        {
            const auto& from = points[i];
            const auto& to = points[(i + 1) % points.size()];

            auto fromY = from.y * scale - top;
            auto toY = to.y * scale - top;

            if (fromY == toY)
                continue;

            segments.add(from.x * scale - left);
            segments.add(fromY);
            segments.add(to.x * scale - left);
            segments.add(toY);
        }
    }

    return segments;
}

double clampedIntegral(double x)
{
    auto inside = std::clamp(x, 0.0, 1.0);
    return inside * inside * 0.5 + std::max(x - 1.0, 0.0);
}

double meanClampedX(double from, double to)
{
    auto run = to - from;

    if (std::abs(run) < 1e-6)
        return std::clamp(from, 0.0, 1.0);

    return (clampedIntegral(to) - clampedIntegral(from)) / run;
}

float referenceCoverage(const Vector<float>& segments, int x, int y, FillRule rule)
{
    auto winding = 0.0;

    for (auto i = 0; i < segments.size(); i += 4)
    {
        auto ax = (double) segments[i] - x;
        auto ay = (double) segments[i + 1] - y;
        auto bx = (double) segments[i + 2] - x;
        auto by = (double) segments[i + 3] - y;

        auto low = std::clamp(std::min(ay, by), 0.0, 1.0);
        auto high = std::clamp(std::max(ay, by), 0.0, 1.0);
        auto height = high - low;

        if (height <= 0.0)
            continue;

        auto slope = 1.0 / (by - ay);
        auto xLow = ax + (low - ay) * slope * (bx - ax);
        auto xHigh = ax + (high - ay) * slope * (bx - ax);

        winding += (by > ay ? height : -height) * (1.0 - meanClampedX(xLow, xHigh));
    }

    auto total = (float) std::abs(winding);

    if (rule == FillRule::NonZero)
        return std::min(total, 1.f);

    auto folded = (total * 0.5f - std::floor(total * 0.5f)) * 2.f;
    return std::min(folded, 2.f - folded);
}

// ------------------------------------------------------------------- shapes

Point onCircle(const Point& centre, float radius, float angle)
{
    return {centre.x + std::cos(angle) * radius,
            centre.y + std::sin(angle) * radius};
}

// A rotary indicator of the ring-and-pointer kind: an arc and a pointer as two
// contours of one path, wound the same way round. The one shape here whose two
// contours overlap - so it is also where a lost segment shows as a seam through
// the join rather than as a nick in an outline.
Path knobIndicator(float size, float value)
{
    auto centre = Point {size * 0.5f, size * 0.5f};
    auto outer = size * 0.5f - 1.f;
    auto thickness = std::max(2.f, size * 0.12f);
    auto from = pi * 0.75f;
    auto to = from + pi * 1.5f * value;
    auto inner = outer - thickness;
    auto steps = 48;

    auto path = Path {};
    path.moveTo(onCircle(centre, outer, from));

    for (auto i = 1; i <= steps; ++i)
        path.lineTo(
            onCircle(centre, outer, from + (to - from) * (float) i / (float) steps));

    for (auto i = steps; i >= 0; --i)
        path.lineTo(
            onCircle(centre, inner, from + (to - from) * (float) i / (float) steps));

    path.close();

    auto pointerWidth = std::max(1.5f, size * 0.045f);
    auto tip = onCircle(centre, outer - thickness * 0.5f, to);
    auto across = Point {std::cos(to) * pointerWidth, std::sin(to) * pointerWidth};

    path.moveTo({centre.x - across.x, centre.y - across.y});
    path.lineTo({tip.x - across.x, tip.y - across.y});
    path.lineTo({tip.x + across.x, tip.y + across.y});
    path.lineTo({centre.x + across.x, centre.y + across.y});
    path.close();
    return path;
}

// Wound through itself, so the middle is covered twice: non-zero fills it and
// even-odd leaves a hole. A backdrop out by one winding cannot hide behind
// saturation here, which is what makes this the shape worth checking the rule on.
Path selfIntersectingStar(const Rect& bounds)
{
    auto centre = bounds.center();
    auto radius = std::min(bounds.w, bounds.h) * 0.5f - 1.f;

    auto path = Path {};

    for (auto i = 0; i < 5; ++i)
    {
        auto angle = -pi * 0.5f + (float) i * 4.f * pi / 5.f;
        auto point = onCircle(centre, radius, angle);

        if (i == 0)
            path.moveTo(point);
        else
            path.lineTo(point);
    }

    path.close();
    return path;
}

// A long thin diagonal: many tile rows, two tile columns in each. Binning by a
// segment's bounding box would file it under every tile of a square instead, so
// this is the shape that says the clip to the tile row is really happening.
Path thinDiagonal(float width, float height)
{
    auto path = Path {};
    path.moveTo({2.f, 10.f});
    path.lineTo({width - 2.f, height - 2.f});
    path.lineTo({width - 2.f, height - 8.f});
    path.lineTo({2.f, 4.f});
    path.close();
    return path;
}

// -------------------------------------------------------------------- harness

struct Comparison
{
    bool ran = false;
    float worst = 0.f;
    float worstExpected = 0.f;
    float worstActual = 0.f;
    int pixelsOver = 0;
    int worstX = 0;
    int worstY = 0;
    long long segmentTests = 0;
    long long unbinnedTests = 0;
};

Comparison compareAgainstReference(const Path& path,
                                   float scale,
                                   FillRule rule,
                                   Point phase = {})
{
    auto result = Comparison {};

    if (!GPU::Device::shared().isValid())
        return result;

    auto rasterizer = PathRasterizer {};
    rasterizer.setPixelPhase(phase);
    auto coverage = rasterize(rasterizer, path, scale, rule);

    if (coverage.empty())
        return result;

    auto width = rasterizer.getCoverageWidth();
    auto height = rasterizer.getCoverageHeight();
    auto segments = referenceSegments(path, scale, rasterizer.getCoveredBounds());

    result.ran = true;
    result.segmentTests = rasterizer.getSegmentTests();
    result.unbinnedTests = (long long) width * (long long) height
                           * (long long) rasterizer.getSegmentCount();

    for (auto y = 0; y < height; ++y)
    {
        for (auto x = 0; x < width; ++x)
        {
            auto expected = referenceCoverage(segments, x, y, rule);
            auto actual = coverage[y * width + x];
            auto difference = std::abs(actual - expected);

            if (difference > tolerance)
                ++result.pixelsOver;

            if (difference > result.worst)
            {
                result.worst = difference;
                result.worstExpected = expected;
                result.worstActual = actual;
                result.worstX = x;
                result.worstY = y;
            }
        }
    }

    return result;
}

void expectMatchesReference(const Path& path,
                            float scale,
                            FillRule rule,
                            Point phase = {})
{
    auto result = compareAgainstReference(path, scale, rule, phase);

    if (!result.ran)
        return;

    auto where = Strings::format(
        "{} pixels past tolerance, worst at ({}, {}): expected {}, read back {}",
        result.pixelsOver,
        result.worstX,
        result.worstY,
        result.worstExpected,
        result.worstActual);

    check(result.pixelsOver == 0, where);
}
} // namespace

// A circle is the shape whose outline crosses a tile boundary at every angle, so
// it is where a clip that is right for axis-aligned edges and wrong for the rest
// would show.
auto tEllipse = test("PathRasterizer/ellipseMatchesUnbinned") = []
{
    auto path = Path {};
    path.addEllipse({4.f, 4.f, 72.f, 72.f});

    expectMatchesReference(path, 1.f, FillRule::NonZero);
    expectMatchesReference(path, 2.f, FillRule::NonZero);
};

// Straight edges, and corners where four tiles meet an outline at once.
auto tRoundedRect = test("PathRasterizer/roundedRectMatchesUnbinned") = []
{
    auto path = Path {};
    path.addRoundedRect({3.f, 3.f, 200.f, 90.f}, 22.f);

    expectMatchesReference(path, 1.f, FillRule::NonZero);
};

// Both rules on the shape that tells them apart. Under even-odd the doubly-wound
// middle folds back to empty, so a backdrop out by one winding inverts a region
// instead of hiding under saturation.
auto tStarRules = test("PathRasterizer/selfIntersectingStarMatchesUnbinned") = []
{
    auto path = selfIntersectingStar({2.f, 2.f, 180.f, 180.f});

    expectMatchesReference(path, 1.f, FillRule::NonZero);
    expectMatchesReference(path, 1.f, FillRule::EvenOdd);
    expectMatchesReference(path, 2.f, FillRule::EvenOdd);
};

// At the sizes a knob is actually laid out at - which is also the resize case,
// since a re-laid-out knob rebuilds its mask from scratch at the new size.
auto tKnobSizes = test("PathRasterizer/knobIndicatorMatchesUnbinnedAtEverySize") = []
{
    for (auto size: {18.f, 57.f, 129.f})
        expectMatchesReference(knobIndicator(size, 0.7f), 2.f, FillRule::NonZero);
};

// And through its travel, which is what a knob being dragged does to its mask.
auto tKnobValues =
    test("PathRasterizer/knobIndicatorMatchesUnbinnedThroughTravel") = []
{
    for (auto value: {0.02f, 0.25f, 0.5f, 0.75f, 1.f})
        expectMatchesReference(knobIndicator(64.f, value), 2.f, FillRule::NonZero);
};

// Bounding-box binning would file this segment under every tile of a square.
auto tDiagonal = test("PathRasterizer/thinDiagonalMatchesUnbinned") = []
{ expectMatchesReference(thinDiagonal(240.f, 180.f), 1.f, FillRule::NonZero); };

// The gap to the left of an edge that moves a tiny fraction of a pixel per row.
auto tNearlyVertical = test("PathRasterizer/nearlyVerticalEdgeMatchesUnbinned") = []
{
    for (auto lean: {0.0001f, 0.0003f, 0.001f, 0.01f, -0.0003f, -0.001f})
    {
        auto path = Path {};
        path.addRect({0.f, 0.f, 1.f, 64.f});
        path.moveTo({14.f, 0.f});
        path.lineTo({40.f, 0.f});
        path.lineTo({40.f, 64.f});
        path.lineTo({14.f + lean, 64.f});
        path.close();

        expectMatchesReference(path, 1.f, FillRule::NonZero);
        expectMatchesReference(path, 1.f, FillRule::EvenOdd);
    }
};

// A path drawn at a sub-pixel position on the screen is rasterized into the
// screen's pixels rather than its own: the phase moves the grid, so the covered
// bounds less the phase land on whole pixels, and still enclose the path.
auto tPhaseMovesTheGrid = test("PathRasterizer/aPhaseLandsTheCoverageOnTheGrid") = []
{
    auto path = Path {};
    path.addRect({10.3f, 4.7f, 20.f, 10.f});

    for (auto scale: {1.f, 1.25f, 2.f})
    {
        for (auto phase: {Point {}, Point {0.4f, 0.75f}, Point {0.875f, 0.125f}})
        {
            auto rasterizer = PathRasterizer {};
            rasterizer.setScale(scale);
            rasterizer.setPixelPhase(phase);
            rasterizer.setPath(path);

            auto covered = rasterizer.getCoveredBounds();
            auto left = covered.x * scale + phase.x;
            auto top = covered.y * scale + phase.y;

            check(std::abs(left - std::round(left)) < 1e-3f,
                  Strings::format("left at {} for scale {}", left, scale));
            check(std::abs(top - std::round(top)) < 1e-3f,
                  Strings::format("top at {} for scale {}", top, scale));

            check(covered.x <= 10.3f && covered.y <= 4.7f);
            check(covered.x + covered.w >= 30.3f && covered.y + covered.h >= 14.7f);

            check(std::abs(covered.w * scale - (float) rasterizer.getCoverageWidth())
                  < 1e-3f);
        }
    }
};

// What the phase means: the coverage of a path rasterized a fraction of a pixel
// along is the coverage of the same path moved that fraction, rasterized
// without one -- texel for texel.
auto tPhaseIsATranslation =
    test("PathRasterizer/aPhaseRasterizesThePathMovedByIt") = []
{
    if (!GPU::Device::shared().isValid())
        return;

    for (auto scale: {1.25f, 2.f})
    {
        auto phase = Point {0.5f, 0.25f};

        auto path = Path {};
        path.addEllipse({3.3f, 2.1f, 21.f, 13.f});

        auto moved = Path {};
        moved.addEllipse(
            {3.3f + phase.x / scale, 2.1f + phase.y / scale, 21.f, 13.f});

        auto shifted = PathRasterizer {};
        shifted.setPixelPhase(phase);
        auto atPhase = rasterize(shifted, path, scale);

        auto plain = PathRasterizer {};
        auto atZero = rasterize(plain, moved, scale);

        if (atPhase.empty() || atZero.empty())
            continue;

        check(shifted.getCoverageWidth() == plain.getCoverageWidth());
        check(shifted.getCoverageHeight() == plain.getCoverageHeight());

        auto worst = 0.f;

        for (auto i = 0; i < std::min(atPhase.size(), atZero.size()); ++i)
            worst = std::max(worst, std::abs(atPhase[i] - atZero[i]));

        check(worst <= tolerance, Strings::format("worst texel off by {}", worst));
    }
};

// And the binning is as right at a phase as without one.
auto tPhaseMatchesUnbinned =
    test("PathRasterizer/aPhasedEllipseMatchesUnbinned") = []
{
    auto path = Path {};
    path.addEllipse({4.f, 4.f, 72.f, 72.f});

    expectMatchesReference(path, 1.25f, FillRule::NonZero, {0.3f, 0.6f});
    expectMatchesReference(path, 2.f, FillRule::NonZero, {0.875f, 0.5f});
};

// The point of the exercise: a path is priced by its outline, not by its area.
// A circle's outline grows with its radius while its box grows with the square,
// so doubling the size must not double the ratio's denominator.
//
// Only the counters, which setPath settles on the CPU - no dispatch, and no
// reference walk. Reading them is what this test is for, and at 512 square the
// pixel-by-pixel reference would cost more than the rest of the suite put
// together. That the coverage is also right is ellipseMatchesUnbinned's job, at
// a size the reference can afford.
auto tBinningCutsWork = test("PathRasterizer/binningCutsWorkWithArea") = []
{
    if (!GPU::Device::shared().isValid())
        return;

    auto path = Path {};
    path.addEllipse({0.f, 0.f, 512.f, 512.f});

    auto rasterizer = PathRasterizer {};
    rasterizer.setScale(1.f);
    rasterizer.setPath(path, FillRule::NonZero);

    auto unbinnedTests = (long long) rasterizer.getCoverageWidth()
                         * (long long) rasterizer.getCoverageHeight()
                         * (long long) rasterizer.getSegmentCount();

    check(rasterizer.getSegmentTests() > 0);
    check(rasterizer.getSegmentTests() * 20 < unbinnedTests);
};

// The array the counting sort fills is sized to a bound, because the count is
// what the clip finds and the clip is on the GPU. A bound that came up short
// would be the quietest failure in the rasterizer: the write is guarded, so what
// happens is that some tile silently loses a segment and an edge goes soft in
// one place.
//
// So it is checked directly, on the shapes that stretch the two terms it is made
// of - a segment crossing many rows, one crossing many columns, and one doing
// both - rather than only where a picture happens to notice.
auto tEntryBoundHolds = test("PathRasterizer/theEntryBoundIsOne") = []
{
    auto paths = Vector<Path> {};
    paths.add(thinDiagonal(240.f, 180.f));
    paths.add(knobIndicator(96.f, 0.7f));
    paths.add(selfIntersectingStar({2.f, 2.f, 180.f, 180.f}));

    auto wide = Path {};
    wide.addEllipse({0.f, 0.f, 900.f, 40.f});
    paths.add(wide);

    auto tall = Path {};
    tall.addEllipse({0.f, 0.f, 40.f, 900.f});
    paths.add(tall);

    // A single segment running corner to corner, which is the shape the bound's
    // "twice the rows it crosses" term exists for.
    auto slash = Path {};
    slash.moveTo({4.f, 4.f});
    slash.lineTo({500.f, 400.f});
    slash.lineTo({500.f, 396.f});
    paths.add(slash);

    auto rasterizer = PathRasterizer {};

    for (const auto& path: paths)
    {
        for (auto scale: {1.f, 2.f, 3.f})
        {
            rasterizer.setScale(scale);
            rasterizer.setPath(path);

            auto counted = rasterizer.getEntryCount();
            auto reserved = rasterizer.getEntryBound();

            check(counted <= reserved,
                  Strings::format("{} entries in room for {}", counted, reserved));

            // And a bound rather than a shrug. Loose enough that the derivation
            // has room to be conservative, tight enough that reserving the whole
            // tile grid per segment would not pass.
            check(reserved <= counted * 2 + 64,
                  Strings::format("{} reserved for {}", reserved, counted));
        }
    }
};

// Every comparison above self-skips on an invalid mask texture, so the whole
// directory can go green having rasterized nothing; EACP_REQUIRE_GPU=1 fails.
auto tCoverageIsPresentWhenRequired =
    test("PathRasterizer/coverageIsPresentWhenRequired") = []
{
    if (!getEnvFlag("EACP_REQUIRE_GPU") || !GPU::Device::shared().isValid())
        return;

    auto path = Path {};
    path.addEllipse({0.f, 0.f, 64.f, 64.f});

    auto rasterizer = PathRasterizer {};
    rasterizer.setScale(1.f);
    rasterizer.setPath(path, FillRule::NonZero);

    check(!rasterizer.isEmpty());

    auto commands = GPU::Device::shared().makeCommandBuffer();

    {
        auto pass = commands.beginCompute();
        rasterizer.dispatch(pass);
    }

    commands.commit();

    check(rasterizer.getCoverage().isValid(),
          "EACP_REQUIRE_GPU=1 but the rasterizer has no coverage texture - "
          "every comparison in this directory would have skipped and reported "
          "a pass");
};
