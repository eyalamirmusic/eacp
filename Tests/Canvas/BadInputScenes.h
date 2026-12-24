#pragma once

#include "Common.h"

// Scenes with bad input (Canvas/README.md, "Bad input"), each with a scene of
// good input that must draw the same bytes: an empty one where nothing is
// drawn. A probe square after the bad call shows the state is unchanged.
namespace CanvasBadInputScenes
{
using CanvasTesting::Scene;

struct BadInputCase
{
    const char* name;
    const char* format;
    const char* bad;
    const char* same;
};

constexpr auto probe = "rect 2 2 3 3\nfill\n";

inline const BadInputCase badInputCases[] = {
    // Fills and clips with NaN, infinite or far coordinates.
    {"fill/nan", "alpha", "m 4 4\nl 28 6\nl nan 28\nz\nfill\n", ""},
    {"fill/infQuad", "alpha", "m 4 4\nq inf 20 28 28\nl 4 28\nz\nfill\n", ""},
    {"fill/ninfCubic", "alpha", "m 4 4\nc 20 -inf 28 10 28 28\nz\nfill\n", ""},
    {"fill/nanMove", "alpha", "m nan 4\nl 28 6\nl 6 26\nz\neofill\n", ""},
    {"fill/nanSubpath",
     "alpha",
     "m 4 4\nl nan 8\nl 8 12\nz\nm 16 16\nl 28 16\nl 28 28\nl 16 28\nz\nfill\n",
     ""},
    {"fill/infRect", "alpha", "rect 4 4 inf 10\nfill\n", ""},
    {"fill/nanEllipse", "alpha", "ellipse 4 4 20 nan\nfill\n", ""},
    {"fill/far",
     "alpha",
     "rect -1e10 -1e10 2e10 2e10\nfill\n",
     "fillrect 0 0 32 32\n"},
    {"fill/farTriangle",
     "alpha",
     "m -1e300 -1e300\nl 1e300 -1e300\nl 0 1e300\nz\nfill\n",
     "fillrect 0 0 32 32\n"},
    {"fill/farthestTriangle",
     "alpha",
     "m -1.7e308 -1.7e308\nl 1.7e308 -1.7e308\nl 0 1.7e308\nz\nfill\n",
     "fillrect 0 0 32 32\n"},
    {"fill/farthestBand",
     "alpha",
     "m -1.7e308 2\nl 1.7e308 30\nl 1.7e308 2\nz\nfill\n",
     "fillrect 0 2 32 14\n"},
    {"rrect/negative",
     "alpha",
     "rrect 4 4 20 20 -4 -6\nfill\n",
     "rrect 4 4 20 20 0 0\nfill\n"},
    {"rrect/nan",
     "alpha",
     "rrect 4 4 20 20 nan 4\nfill\n",
     "rrect 4 4 20 20 0 4\nfill\n"},
    {"clip/nan",
     "alpha",
     "save\nm 4 4\nl 28 6\nl nan 28\nz\nclip\nrect 0 0 32 32\nfill\nrestore\n",
     ""},
    {"clip/infRect",
     "alpha",
     "save\nrect 4 4 inf 10\nclip\nfillrect 0 0 32 32\nrestore\n",
     ""},
    {"clip/nanThenRect",
     "alpha",
     "save\nrect 2 2 20 20\nclip\nm nan 0\nl 9 9\nl 0 9\nz\nclip\nfillrect 0 0 32 32\nrestore\n",
     ""},

    // Strokes.
    {"stroke/nanPoint", "alpha", "m 4 4\nl 28 nan\nl 6 26\nstroke\n", ""},
    {"stroke/infPoint", "alpha", "width 3\nm 4 4\nl inf 6\nstroke\n", ""},
    {"stroke/nanCtm",
     "alpha",
     "save\nctm nan 0 0 1 0 0\nm 4 4\nl 28 6\nstroke\nrestore\n",
     ""},
    {"stroke/infCtm",
     "alpha",
     "save\nctm 1 0 0 1 inf 0\nm 4 4\nl 28 6\nstroke\nrestore\n",
     ""},
    {"stroke/zeroCtm",
     "alpha",
     "save\nctm 0 0 0 0 0 0\nwidth 4\nm 4 4\nl 28 6\nstroke\nrestore\n",
     ""},
    {"stroke/overflowingCtm",
     "alpha",
     "save\nctm 1e307 0 0 1e307 0 0\nwidth 1e-307\nm 4 4\nl 28 6\nstroke\nrestore\n",
     ""},
    {"stroke/overflowingWideCtm",
     "alpha",
     "save\nctm 1e307 0 0 1e307 0 0\nwidth 3e-307\nm 4 4\nl 28 6\nstroke\nrestore\n",
     ""},
    {"width/nan", "alpha", "width nan\nm 4 16\nl 28 16\nstroke\n", ""},
    {"width/inf", "alpha", "width inf\nm 4 16\nl 28 16\nstroke\n", ""},
    {"width/negative", "alpha", "width -2\nm 4 16\nl 28 16\nstroke\n", ""},
    {"width/zero", "alpha", "width 0\nm 4 16\nl 28 16\nstroke\n", ""},
    {"miter/nan",
     "alpha",
     "width 3\nmiter nan\nm 4 4\nl 28 8\nl 4 12\nstroke\n",
     "width 3\nmiter 1000\nm 4 4\nl 28 8\nl 4 12\nstroke\n"},
    {"miter/negative",
     "alpha",
     "width 3\nmiter -1e300\nm 4 4\nl 28 8\nl 4 12\nstroke\n",
     "width 3\nmiter 0\nm 4 4\nl 28 8\nl 4 12\nstroke\n"},

    // Dashes: each bad pattern or phase strokes solid, as the same line without
    // dashes.
    {"dash/nanPhase",
     "alpha",
     "width 2\ndash nan 2 3 2\nm 2 16\nl 30 16\nl 30 4\nstroke\n",
     "width 2\nm 2 16\nl 30 16\nl 30 4\nstroke\n"},
    {"dash/infPhase",
     "alpha",
     "width 2\ndash inf 2 3 2\nm 2 16\nl 30 16\nl 30 4\nstroke\n",
     "width 2\nm 2 16\nl 30 16\nl 30 4\nstroke\n"},
    {"dash/hugePhase",
     "alpha",
     "width 2\ndash 1e300 2 3 2\nm 2 16\nl 30 16\nl 30 4\nstroke\n",
     "width 2\ndash 0 2 3 2\nm 2 16\nl 30 16\nl 30 4\nstroke\n"},
    {"dash/negative",
     "alpha",
     "width 2\ndash 0 3 2 -1 2\nm 2 16\nl 30 16\nl 30 4\nstroke\n",
     "width 2\nm 2 16\nl 30 16\nl 30 4\nstroke\n"},
    {"dash/nanLength",
     "alpha",
     "width 2\ndash 0 2 nan 2\nm 2 16\nl 30 16\nl 30 4\nstroke\n",
     "width 2\nm 2 16\nl 30 16\nl 30 4\nstroke\n"},
    {"dash/allZero",
     "alpha",
     "width 2\ndash 0 2 0 0\nm 2 16\nl 30 16\nl 30 4\nstroke\n",
     "width 2\nm 2 16\nl 30 16\nl 30 4\nstroke\n"},
    {"dash/infGap",
     "alpha",
     "width 2\ndash 0 2 2 inf\nm 2 16\nl 30 16\nl 30 4\nstroke\n",
     "width 2\nm 2 16\nl 4 16\nstroke\n"},
    {"dash/infDash",
     "alpha",
     "width 2\ndash 0 2 inf 2\nm 2 16\nl 30 16\nl 30 4\nstroke\n",
     "width 2\nm 2 16\nl 30 16\nl 30 4\nstroke\n"},
    {"dash/tiny",
     "alpha",
     "width 2\ndash 0 2 1e-300 1e-300\nm 2 16\nl 30 16\nl 30 4\nstroke\n",
     "width 2\nm 2 16\nl 30 16\nl 30 4\nstroke\n"},
    {"dash/denormal",
     "alpha",
     "width 2\ndash 0 2 5e-324 5e-324\nm 2 16\nl 30 16\nstroke\n",
     "width 2\nm 2 16\nl 30 16\nstroke\n"},
    {"dash/manyOnAThinLine",
     "alpha",
     "dash 0 2 1e-6 1e-6\nm 2 16.5\nl 30 16.5\nstroke\n",
     "m 2 16.5\nl 30 16.5\nstroke\n"},
    {"dash/finerThanAPixel",
     "alpha",
     "width 4\ndash 0 3 0.4 0.3 0.2\nm 2 16\nl 30 16\nstroke\n",
     "width 4\nm 2 16\nl 30 16\nstroke\n"},
    {"dash/longLine",
     "alpha",
     "width 3\ndash 0 2 1 1\nm -1e12 16\nl 1e12 16\nstroke\n",
     "width 3\nm -1e12 16\nl 1e12 16\nstroke\n"},

    // Colours and alpha: clamped to 0 to 1, NaN as 0, each before they
    // multiply.
    {"color/nanPart",
     "rgba",
     "fillcolor nan 0.5 0.5 1\nrect 4 4 20 20\nfill\n",
     "fillcolor 0 0.5 0.5 1\nrect 4 4 20 20\nfill\n"},
    {"color/outOfRange",
     "rgba",
     "fillcolor 2 -1 0.5 inf\nrect 4 4 20 20\nfill\n",
     "fillcolor 1 0 0.5 1\nrect 4 4 20 20\nfill\n"},
    {"color/nanAlpha",
     "rgba",
     "fillcolor 1 0 0 nan\nrect 4 4 20 20\nfill\n",
     "fillcolor 1 0 0 0\n"},
    {"color/stroke",
     "rgba",
     "strokecolor -1 nan 2 1\nwidth 3\nm 4 16\nl 28 16\nstroke\n",
     "strokecolor 0 0 1 1\nwidth 3\nm 4 16\nl 28 16\nstroke\n"},
    {"alpha/nan",
     "rgba",
     "save\nalpha nan\nfillcolor 1 0 0 1\nrect 4 4 20 20\nfill\nrestore\n",
     ""},
    {"alpha/large",
     "rgba",
     "alpha 5\nfillcolor 1 0 0 0.5\nrect 4 4 20 20\nfill\n",
     "alpha 1\nfillcolor 1 0 0 0.5\nrect 4 4 20 20\nfill\n"},

    // fillRect.
    {"fillrect/nan", "alpha", "fillrect nan 4 10 10\n", ""},
    {"fillrect/nanSize", "alpha", "fillrect 4 4 10 nan\n", ""},
    {"fillrect/infWidth", "alpha", "fillrect 4 4 inf 10\n", "fillrect 4 4 100 10\n"},
    {"fillrect/negativeInfWidth",
     "alpha",
     "fillrect 4 4 -inf 10\n",
     "fillrect -10 4 14 10\n"},
    {"fillrect/infOrigin", "alpha", "fillrect inf 4 -inf 10\n", ""},
    {"fillrect/huge", "alpha", "fillrect 4 4 1e300 10\n", "fillrect 4 4 100 10\n"},
    {"fillrect/hugeLeft", "alpha", "fillrect -1e300 4 1e300 10\n", ""},

    // Gradients.
    {"linear/nanPoint", "rgba", "linear nan 4 28 28 3 2 0 1 0 0 1 1 0 0 1 1\n", ""},
    {"linear/infPoint", "rgba", "linear 4 4 28 inf 0 2 0 1 0 0 1 1 0 0 1 1\n", ""},
    {"linear/nanCtm",
     "rgba",
     "save\nctm 1 0 nan 1 0 0\nlinear 4 4 28 28 3 2 0 1 0 0 1 1 0 0 1 1\nrestore\n",
     ""},
    {"linear/tooLong", "rgba", "linear 0 0 1e7 0 3 2 0 1 0 0 1 1 0 0 1 1\n", ""},
    {"linear/hugeE10", "rgba", "linear 4 4 28 1e10 3 2 0 1 0 0 1 1 0 0 1 1\n", ""},
    {"linear/tooShort",
     "rgba",
     "linear 16 16 16.000000000001 16 3 2 0 1 0 0 1 1 0 0 1 1\n",
     ""},
    {"radial/nanRadius",
     "rgba",
     "radial 16 16 nan 16 16 12 3 2 0 1 0 0 1 1 0 0 1 1\n",
     ""},
    {"radial/infRadius",
     "rgba",
     "radial 16 16 0 16 16 inf 3 2 0 1 0 0 1 1 0 0 1 1\n",
     ""},
    {"radial/negativeRadius",
     "rgba",
     "radial 16 16 -2 16 16 12 3 2 0 1 0 0 1 1 0 0 1 1\n",
     ""},
    {"radial/nanCentre",
     "rgba",
     "radial 16 16 0 nan 16 12 3 2 0 1 0 0 1 1 0 0 1 1\n",
     ""},
    {"radial/tooLong", "rgba", "radial 0 0 0 0 0 1e7 3 2 0 1 0 0 1 1 0 0 1 1\n", ""},
    {"stops/nanLocation",
     "rgba",
     "linear 4 4 28 28 3 3 0 1 0 0 1 nan 0 1 0 1 1 0 0 1 1\n",
     ""},
    {"stops/infLocation",
     "rgba",
     "linear 4 4 28 28 3 3 0 1 0 0 1 inf 0 1 0 1 1 0 0 1 1\n",
     ""},
    {"stops/nanColour",
     "rgba",
     "linear 4 4 28 28 3 2 0 nan 0 0 1 1 0 0 1 1\n",
     "linear 4 4 28 28 3 2 0 0 0 0 1 1 0 0 1 1\n"},
    {"stops/nanAlpha",
     "rgba",
     "linear 4 4 28 28 3 2 0 1 0 0 nan 1 0 0 1 1\n",
     "linear 4 4 28 28 3 2 0 1 0 0 0 1 0 0 1 1\n"},
    {"stops/outOfRangeColour",
     "rgba",
     "linear 4 4 28 28 3 2 0 -1 2 inf 1 1 0 0 1 -inf\n",
     "linear 4 4 28 28 3 2 0 0 1 1 1 1 0 0 1 0\n"},
};

inline Scene sceneOf(const std::string& name,
                     const std::string& format,
                     const std::string& body)
{
    auto scene = Scene {};
    scene.name = name;
    scene.width = 32;
    scene.height = 32;
    scene.format = format;
    auto stream = std::istringstream {body + probe};

    for (auto line = std::string {}; std::getline(stream, line);)
        if (auto words = CanvasTesting::wordsOf(line); !words.empty())
            scene.commands.add(std::move(words));

    return scene;
}

inline Scene badSceneOf(const BadInputCase& c)
{
    return sceneOf(std::string {"bad/"} + c.name, c.format, c.bad);
}

inline Scene sameSceneOf(const BadInputCase& c)
{
    return sceneOf(std::string {"same/"} + c.name, c.format, c.same);
}

// A glyph outline in 2048ths of an em: a square from 200 to 1400.
inline eacp::Canvas::Path squareGlyph()
{
    auto outline = eacp::Canvas::Path {};
    outline.addRect({200.0, 200.0, 1200.0, 1200.0});
    return outline;
}

struct BadGlyph
{
    const char* name;
    double size;
    double outlineEm;
    eacp::Canvas::Point pen;
};

inline const BadGlyph badGlyphs[] = {
    {"size/nan", NAN, 2048.0, {8.0, 8.0}},
    {"size/inf", INFINITY, 2048.0, {8.0, 8.0}},
    {"size/zero", 0.0, 2048.0, {8.0, 8.0}},
    {"size/negative", -12.0, 2048.0, {8.0, 8.0}},
    {"size/tiny", 1e-300, 2048.0, {8.0, 8.0}},
    {"size/overflowing", 1e306, 1e-300, {8.0, 8.0}},
    {"em/zero", 17.0, 0.0, {8.0, 8.0}},
    {"em/nan", 17.0, NAN, {8.0, 8.0}},
    {"pen/nan", 17.0, 2048.0, {NAN, 8.0}},
    {"pen/inf", 17.0, 2048.0, {8.0, INFINITY}},
    {"pen/far", 17.0, 2048.0, {1e300, 8.0}},
};

// A thin line across the widest bitmap of the compute canvas, 524287 pixels,
// or down the tallest when tall: a step of (4095 + 1/2) / 2^24 pixel per
// column, the largest low half there is, overflowed 32 bits in the last 120
// or so columns before the centre was split.
struct WideThinLine
{
    int width = 0;
    int height = 0;
    eacp::Canvas::Path path;
};

constexpr auto wideThinLength = 524287;
constexpr auto wideThinSlope = 4095.5 / 16777216.0;

inline WideThinLine wideThinLine(bool tall)
{
    auto line = WideThinLine {};
    auto length = (double) wideThinLength;
    auto rise = -0.25 + length * wideThinSlope;
    line.width = tall ? 128 : wideThinLength;
    line.height = tall ? wideThinLength : 128;
    using eacp::Canvas::Point;
    line.path.moveTo(tall ? Point {-0.25, 0.0} : Point {0.0, -0.25});
    line.path.lineTo(tall ? Point {rise, length} : Point {length, rise});
    return line;
}

// Whether the far end of the line, the last column or the top row, is drawn.
inline bool reachesItsEnd(const eacp::Canvas::Mask& mask, bool tall)
{
    for (auto i = 0; i < (tall ? mask.width : mask.height); ++i)
        if ((tall ? mask.at(i, 0) : mask.at(mask.width - 1, i)) != 0)
            return true;

    return false;
}
} // namespace CanvasBadInputScenes
