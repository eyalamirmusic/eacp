#include "Common.h"
#include "ReferenceHairline.h"

#include <eacp/Core/Utils/Random.h>

#include <functional>

using namespace CanvasTesting;
using nano::check;

namespace CanvasHairlineTests
{
struct Bitmap
{
    int width = 0;
    int height = 0;
};

using MakeLines = std::function<Vector<Polyline>(Random&, const Bitmap&)>;

double snapped(Random& random, double value)
{
    switch (random.get(0, 3))
    {
        case 0:
            return std::round(value);
        case 1:
            return std::round(value) + 0.5;
        default:
            return value;
    }
}

Point pointAround(Random& random, const Bitmap& bitmap)
{
    return {snapped(random, random.get(-0.4, 1.4) * bitmap.width),
            snapped(random, random.get(-0.4, 1.4) * bitmap.height)};
}

Vector<Polyline> scattered(Random& random, const Bitmap& bitmap)
{
    auto lines = Vector<Polyline> {};

    for (auto count = random.get(1, 4); count > 0; --count)
    {
        auto& line = lines.create();

        for (auto i = random.get(2, 14); i > 0; --i)
            line.add(pointAround(random, bitmap));

        if (random.get(0, 2) == 0)
            line.add(Point {line[0]});
    }

    return lines;
}

Vector<Polyline> tangle(Random& random, const Bitmap& bitmap)
{
    auto lines = Vector<Polyline> {};
    auto& line = lines.create();
    auto centre = pointAround(random, bitmap);
    auto reach = random.get(1.0, 12.0);

    for (auto i = random.get(20, 300); i > 0; --i)
        line.add({centre.x + random.get(-reach, reach),
                  centre.y + random.get(-reach, reach)});

    return lines;
}

Vector<Polyline> graph(Random& random, const Bitmap& bitmap)
{
    auto lines = Vector<Polyline> {};
    auto& line = lines.create();
    auto step = random.get(0.2, 4.0);
    auto height = random.get(0.0, 0.7) * bitmap.height;

    for (auto x = -2.0 * step; x < bitmap.width + 2.0 * step; x += step)
        line.add({x, bitmap.height / 2.0 + random.get(-height, height)});

    return lines;
}

// Steps of every special slope: level, upright, diagonal and just beside each.
Vector<Polyline> specialSlopes(Random& random, const Bitmap& bitmap)
{
    auto lines = Vector<Polyline> {};
    auto& line = lines.create();
    auto at = pointAround(random, bitmap);
    line.add(at);

    for (auto i = random.get(1, 16); i > 0; --i)
    {
        auto length = snapped(random, random.get(-1.0, 1.0) * bitmap.width);
        auto nudge = random.get(0, 1) == 0 ? 0.0 : random.get(-1e-6, 1e-6);

        switch (random.get(0, 3))
        {
            case 0:
                at = {at.x + length, at.y + nudge};
                break;
            case 1:
                at = {at.x + nudge, at.y + length};
                break;
            case 2:
                at = {at.x + length, at.y + length + nudge};
                break;
            default:
                at = {at.x + length + nudge, at.y - length};
                break;
        }

        line.add(at);
    }

    return lines;
}

Vector<Polyline> singleAxisAligned(Random& random, const Bitmap& bitmap)
{
    auto from = pointAround(random, bitmap);
    auto to = pointAround(random, bitmap);

    if (random.get(0, 1) == 0)
        to.x = from.x;
    else
        to.y = from.y;

    auto lines = Vector<Polyline> {};
    auto& line = lines.create();
    line.add(from);
    line.add(to);
    return lines;
}

Vector<Polyline> farOutside(Random& random, const Bitmap& bitmap)
{
    auto lines = Vector<Polyline> {};
    auto& line = lines.create();

    for (auto i = random.get(2, 6); i > 0; --i)
        line.add({random.get(-3000.0, 3000.0) + bitmap.width / 2.0,
                  random.get(-3000.0, 3000.0) + bitmap.height / 2.0});

    return lines;
}

Bitmap randomBitmap(Random& random)
{
    if (random.get(0, 3) == 0)
        return {random.get(0, 5), random.get(0, 5)};

    return {random.get(1, 90), random.get(1, 70)};
}

ReferenceHairline::PixelCounts checkAgainstReference(const std::string& name,
                                                     int seeds,
                                                     const MakeLines& makeLines)
{
    auto counts = ReferenceHairline::PixelCounts {};
    auto differing = 0;

    for (auto seed = 1; seed <= seeds; ++seed)
    {
        auto random = Random {(unsigned) seed};
        auto bitmap = randomBitmap(random);
        auto lines = makeLines(random, bitmap);
        auto width = random.get(0, 2) == 0 ? 1.0 : random.get(0.01, 1.0);
        auto capExtension = random.get(0, 1) == 0 ? 0.0 : width / 2.0;
        auto stroke =
            hairlineStroke(lines, width, capExtension, bitmap.width, bitmap.height);
        auto expected = ReferenceHairline::hairlineCoverage(
            stroke, bitmap.width, bitmap.height, counts);
        auto actual = hairlineCoverage(stroke, bitmap.width, bitmap.height);

        if (actual.width == expected.width && actual.height == expected.height
            && actual.pixels == expected.pixels)
            continue;

        if (++differing <= 5)
            Console::print(Strings::format("{}: seed {} differs", name, seed));
    }

    Console::print(
        Strings::format("{}: {} masks, {} pixels covered, {} where whole columns "
                        "meet, {} where they meet ends, {} clamped",
                        name,
                        seeds,
                        counts.covered,
                        counts.wholesMet,
                        counts.wholesMetEnds,
                        counts.clamped));
    check(differing == 0);
    check(counts.covered > 0);
    return counts;
}

auto tScattered = nano::test("Canvas/Hairline/polylinesMatchReference") = []
{
    auto counts = checkAgainstReference("polylines", 4000, scattered);
    check(counts.wholesMet > 0);
    check(counts.wholesMetEnds > 0);
};

auto tTangles = nano::test("Canvas/Hairline/tanglesMatchReference") = []
{
    auto counts = checkAgainstReference("tangles", 2000, tangle);
    check(counts.wholesMet > 0);
    check(counts.wholesMetEnds > 0);
    check(counts.clamped > 0);
};

auto tGraphs = nano::test("Canvas/Hairline/graphsMatchReference") = []
{ checkAgainstReference("graphs", 2000, graph); };

auto tSpecialSlopes = nano::test("Canvas/Hairline/specialSlopesMatchReference") = []
{ checkAgainstReference("special slopes", 4000, specialSlopes); };

auto tAxisAligned = nano::test("Canvas/Hairline/rectanglesMatchReference") = []
{ checkAgainstReference("rectangles", 4000, singleAxisAligned); };

auto tFarOutside = nano::test("Canvas/Hairline/farOutsideMatchesReference") = []
{ checkAgainstReference("far outside", 4000, farOutside); };
} // namespace CanvasHairlineTests
