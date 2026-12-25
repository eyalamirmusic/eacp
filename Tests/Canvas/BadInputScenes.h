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

    // A shape with a shadow asks whether its clip's sides are whole.
    {"clip/hugeShadowedFill",
     "rgba",
     "save\nrect 8 8 1e300 1e300\nclip\nshadow 2 -2 0 1 0 0 1\n"
     "rect 4 4 16.5 16.5\nfill\nrestore\n",
     "save\nrect 8 8 100 100\nclip\nshadow 2 -2 0 1 0 0 1\n"
     "rect 4 4 16.5 16.5\nfill\nrestore\n"},
    {"clip/hugeShadowedFillRect",
     "rgba",
     "save\nrect 8 8 1e17 1e17\nclip\nshadow 2 -2 0 1 0 0 1\n"
     "fillrect 4 4 16.5 16.5\nrestore\n",
     "save\nrect 8 8 100 100\nclip\nshadow 2 -2 0 1 0 0 1\n"
     "fillrect 4 4 16.5 16.5\nrestore\n"},
    {"clip/hugeLeftShadowedFill",
     "rgba",
     "save\nrect -1e300 -1e300 1e300 1e300\nclip\nshadow 2 -2 0 1 0 0 1\n"
     "rect -4 -4 16.5 16.5\nfill\nrestore\n",
     "save\nrect -100 -100 100 100\nclip\nshadow 2 -2 0 1 0 0 1\n"
     "rect -4 -4 16.5 16.5\nfill\nrestore\n"},
    {"clip/farthestShadowedFill",
     "rgba",
     "save\nm -1.7e308 8\nl 1.7e308 8\nl 1.7e308 1.7e308\nl -1.7e308 1.7e308\nz\n"
     "clip\nshadow 2 -2 0 1 0 0 1\nrect -4 4 16.5 16.5\nfill\nrestore\n",
     "save\nrect -100 8 200 100\nclip\nshadow 2 -2 0 1 0 0 1\n"
     "rect -4 4 16.5 16.5\nfill\nrestore\n"},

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

    // Shadows.
    {"shadow/largeAlpha",
     "rgba",
     "save\nshadow 4 -4 2 1 0 0 5\nfillcolor 0 0 1 0.5\nrect 6 6 16 16\nfill\n"
     "restore\n",
     "save\nshadow 4 -4 2 1 0 0 1\nfillcolor 0 0 1 0.5\nrect 6 6 16 16\nfill\n"
     "restore\n"},
    {"shadow/infAlphaUnderAlpha",
     "rgba",
     "save\nshadow 4 -4 2 1 0 0 inf\nalpha 0.5\nfillrect 6 6 16 16\nrestore\n",
     "save\nshadow 4 -4 2 1 0 0 1\nalpha 0.5\nfillrect 6 6 16 16\nrestore\n"},
    {"shadow/largeAlphaStroke",
     "rgba",
     "save\nshadow 4 -4 2 1 0 0 5\nstrokecolor 0 0 1 0.5\nwidth 3\nm 4 20\nl 28 20\n"
     "stroke\nrestore\n",
     "save\nshadow 4 -4 2 1 0 0 1\nstrokecolor 0 0 1 0.5\nwidth 3\nm 4 20\nl 28 20\n"
     "stroke\nrestore\n"},
    {"shadow/largeAlphaGradient",
     "rgba",
     "save\nshadow 4 -4 2 1 0 0 5\nalpha 0.5\nrect 6 6 16 16\nclip\n"
     "linear 8 8 18 18 0 2 0 1 0 0 1 1 0 0 1 1\nrestore\n",
     "save\nshadow 4 -4 2 1 0 0 1\nalpha 0.5\nrect 6 6 16 16\nclip\n"
     "linear 8 8 18 18 0 2 0 1 0 0 1 1 0 0 1 1\nrestore\n"},
    {"shadow/largeAlphaLayer",
     "rgba",
     "save\nshadow 4 -4 2 1 0 0 5\nalpha 0.5\nlayer\nfillrect 6 6 16 16\nendlayer\n"
     "restore\n",
     "save\nshadow 4 -4 2 1 0 0 1\nalpha 0.5\nlayer\nfillrect 6 6 16 16\nendlayer\n"
     "restore\n"},
    {"shadow/colour",
     "rgba",
     "save\nshadow 4 -4 2 -1 nan inf 1\nrect 6 6 16 16\nfill\nrestore\n",
     "save\nshadow 4 -4 2 0 0 1 1\nrect 6 6 16 16\nfill\nrestore\n"},
    {"shadow/nanAlpha",
     "rgba",
     "save\nshadow 4 -4 2 1 0 0 nan\nrect 6 6 16 16\nfill\nrestore\n",
     "rect 6 6 16 16\nfill\n"},
    {"shadow/negativeAlpha",
     "rgba",
     "save\nshadow 4 -4 2 1 0 0 -1\nrect 6 6 16 16\nfill\nrestore\n",
     "rect 6 6 16 16\nfill\n"},
    {"shadow/nanOffset",
     "rgba",
     "save\nshadow nan -4 2 1 0 0 1\nrect 6 6 16 16\nfill\nrestore\n",
     "save\nshadow 0 -4 2 1 0 0 1\nrect 6 6 16 16\nfill\nrestore\n"},
    {"shadow/infOffset",
     "rgba",
     "save\nshadow inf -inf 2 1 0 0 1\nrect 6 6 16 16\nfill\nrestore\n",
     "rect 6 6 16 16\nfill\n"},
    {"shadow/infOffsetLayer",
     "rgba",
     "save\nshadow 4 inf 2 1 0 0 1\nlayer\nfillrect 6 6 16 16\nendlayer\nrestore\n",
     "fillrect 6 6 16 16\n"},
    {"shadow/nanBlur",
     "rgba",
     "save\nshadow 4 -4 nan 1 0 0 1\nrect 6 6 16 16\nfill\nrestore\n",
     "save\nshadow 4 -4 0 1 0 0 1\nrect 6 6 16 16\nfill\nrestore\n"},
    {"shadow/infBlur",
     "rgba",
     "save\nshadow 4 -4 inf 1 0 0 1\nrect 6 6 16 16\nfill\nrestore\n",
     "rect 6 6 16 16\nfill\n"},
    {"shadow/infBlurLayer",
     "rgba",
     "save\nshadow 4 -4 inf 1 0 0 1\nlayer\nfillrect 6 6 16 16\nendlayer\nrestore\n",
     "fillrect 6 6 16 16\n"},

    // Transparency layers.
    {"layer/nanX",
     "rgba",
     "layerrect nan 4 10 10\nfillrect 0 0 32 32\nendlayer\n",
     ""},
    {"layer/nanWidth",
     "rgba",
     "layerrect 4.5 4 nan 10\nfillrect 0 0 32 32\nendlayer\n",
     ""},
    {"layer/infWidth",
     "rgba",
     "layerrect 4 4 inf 10\nfillrect 0 0 32 32\nendlayer\n",
     ""},
    {"layer/infOrigin",
     "rgba",
     "layerrect -inf 4 inf 10\nfillrect 0 0 32 32\nendlayer\n",
     ""},
    {"layer/hugeWidth",
     "rgba",
     "layerrect 4 4 1e300 10\nfillrect 0 0 32 32\nendlayer\n",
     "fillrect 4 4 28 10\n"},
    {"layer/nanRectWithShadow",
     "rgba",
     "save\nshadow 4 -4 2 1 0 0 1\nlayerrect 4 4 nan 10\nfillrect 0 0 32 32\n"
     "endlayer\nrestore\n",
     ""},
    {"layer/nanRectInLayer",
     "rgba",
     "layerrect 4 4 20 20\nlayerrect 4 4 10 inf\nfillrect 0 0 32 32\nendlayer\n"
     "fillrect 8 8 4 4\nendlayer\n",
     "fillrect 8 8 4 4\n"},
    {"layer/nanRectCopy",
     "rgba",
     "fillrect 0 0 32 32\nsave\nblend 17\nlayerrect 4 4 inf 10\nendlayer\n"
     "restore\n",
     "fillrect 0 0 32 32\n"},
    {"layer/nanAlpha",
     "rgba",
     "save\nalpha nan\nlayer\nfillrect 4 4 20 20\nendlayer\nrestore\n",
     ""},
    {"layer/largeAlpha",
     "rgba",
     "save\nalpha 5\nlayer\nfillcolor 1 0 0 0.5\nfillrect 4 4 20 20\nendlayer\n"
     "restore\n",
     "save\nalpha 1\nlayer\nfillcolor 1 0 0 0.5\nfillrect 4 4 20 20\nendlayer\n"
     "restore\n"},
    {"layer/endAlone",
     "rgba",
     "fillcolor 1 0 0 0.5\nendlayer\n",
     "fillcolor 1 0 0 0.5\n"},
    {"layer/endRestores",
     "rgba",
     "save\nfillcolor 1 0 0 1\nrect 0 0 4 4\nclip\nendlayer\n",
     ""},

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
    {"imageShadow/largeAlpha",
     "rgba",
     "save\npixels 1 1 0000ffff\nshadow 4 -4 2 1 0 0 5\nalpha 0.5\n"
     "image 6 6 16 16\nrestore\n",
     "save\npixels 1 1 0000ffff\nshadow 4 -4 2 1 0 0 1\nalpha 0.5\n"
     "image 6 6 16 16\nrestore\n"},
    {"imageShadow/colour",
     "rgba",
     "save\npixels 1 1 0000ffff\nshadow 4 -4 2 -1 nan inf 1\n"
     "image 6 6 16 16\nrestore\n",
     "save\npixels 1 1 0000ffff\nshadow 4 -4 2 0 0 1 1\n"
     "image 6 6 16 16\nrestore\n"},
    {"imageShadow/nanAlpha",
     "rgba",
     "save\npixels 1 1 0000ffff\nshadow 4 -4 2 1 0 0 nan\n"
     "image 6 6 16 16\nrestore\n",
     "pixels 1 1 0000ffff\nimage 6 6 16 16\n"},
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

// A half-transparent glyph over a red shadow of `shadowAlpha`.
template <typename CanvasType>
eacp::Canvas::ColorBitmap shadowedGlyph(CanvasType&& canvas, double shadowAlpha)
{
    auto style = eacp::Canvas::GlyphStyle {};
    style.size = 24.0;
    canvas.setShadow({4.0, -4.0}, 2.0, 1.0, 0.0, 0.0, shadowAlpha);
    canvas.setFillColor(0.0, 0.0, 1.0, 0.5);
    canvas.fillGlyph(squareGlyph(), style, {6.0, 8.0});
    return canvas.getBitmap();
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
