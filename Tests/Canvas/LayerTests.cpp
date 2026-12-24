#include "Common.h"

using namespace CanvasTesting;

namespace CanvasLayerTests
{
using nano::check;

// The backdrop after a layer of translucent ink: through no clip, through one
// covering 101/255, and at a global alpha of 0.4.
struct Composited
{
    Rgba8 whole;
    Rgba8 clipped;
    Rgba8 faded;
};

struct RecordedMode
{
    int mode;
    Composited premultiplied;
    Composited alphaIgnored;
};

constexpr RecordedMode recordedModes[] = {
    {0,
     {{79, 129, 131, 217}, {96, 83, 149, 194}, {96, 84, 149, 194}},
     {{79, 129, 131, 255}, {96, 83, 149, 194}, {96, 84, 149, 194}}},
    {1,
     {{72, 79, 127, 217}, {93, 63, 148, 194}, {93, 64, 147, 194}},
     {{64, 49, 112, 255}, {90, 51, 142, 255}, {90, 52, 141, 255}}},
    {2,
     {{122, 134, 180, 217}, {113, 86, 168, 194}, {113, 86, 168, 194}},
     {{122, 134, 180, 255}, {113, 86, 168, 255}, {113, 86, 168, 255}}},
    {3,
     {{93, 100, 174, 217}, {101, 72, 166, 194}, {101, 73, 166, 194}},
     {{75, 70, 151, 255}, {94, 60, 157, 255}, {94, 61, 157, 255}}},
    {4,
     {{79, 84, 131, 217}, {96, 66, 149, 194}, {96, 66, 149, 194}},
     {{79, 54, 131, 255}, {96, 54, 149, 255}, {96, 54, 149, 255}}},
    {5,
     {{115, 129, 176, 217}, {110, 83, 167, 194}, {110, 84, 167, 194}},
     {{107, 129, 161, 255}, {107, 83, 161, 255}, {107, 84, 161, 255}}},
    {6,
     {{128, 191, 217, 217}, {115, 105, 188, 194}, {115, 110, 188, 194}},
     {{121, 160, 215, 255}, {112, 93, 182, 255}, {112, 98, 182, 255}}},
    {7,
     {{0, 68, 163, 217}, {51, 59, 161, 194}, {51, 60, 161, 194}},
     {{0, 28, 90, 255}, {0, 43, 132, 255}, {0, 44, 132, 255}}},
    {8,
     {{102, 96, 175, 217}, {105, 70, 166, 194}, {105, 71, 166, 194}},
     {{89, 67, 155, 255}, {99, 59, 158, 255}, {99, 59, 158, 255}}},
    {9,
     {{83, 122, 160, 217}, {97, 80, 160, 194}, {97, 81, 160, 194}},
     {{75, 114, 145, 255}, {94, 77, 154, 255}, {94, 78, 154, 255}}},
    {10,
     {{96, 102, 140, 217}, {103, 72, 153, 194}, {103, 73, 153, 194}},
     {{81, 102, 110, 255}, {97, 72, 141, 255}, {97, 73, 141, 255}}},
    {11,
     {{111, 113, 148, 217}, {109, 77, 156, 194}, {109, 78, 156, 194}},
     {{111, 113, 148, 255}, {109, 77, 156, 255}, {109, 78, 156, 255}}},
    {12,
     {{68, 118, 120, 217}, {92, 79, 145, 194}, {92, 79, 145, 194}},
     {{60, 88, 105, 255}, {89, 67, 139, 255}, {89, 67, 139, 255}}},
    {13,
     {{115, 84, 176, 217}, {110, 66, 167, 194}, {110, 66, 168, 194}},
     {{112, 48, 177, 255}, {109, 52, 168, 255}, {109, 51, 168, 255}}},
    {14,
     {{68, 118, 120, 217}, {92, 79, 145, 194}, {92, 80, 145, 194}},
     {{53, 92, 101, 255}, {86, 70, 138, 255}, {86, 69, 137, 255}}},
    {15,
     {{125, 96, 185, 217}, {114, 70, 171, 194}, {114, 70, 171, 194}},
     {{140, 87, 194, 255}, {119, 66, 173, 255}, {120, 67, 174, 255}}},
    {16,
     {{0, 0, 0, 0}, {65, 33, 97, 108}, {0, 0, 0, 0}},
     {{0, 0, 0, 0}, {65, 33, 97, 108}, {0, 0, 0, 0}}},
    {17,
     {{26, 102, 51, 128}, {75, 73, 117, 159}, {10, 41, 20, 51}},
     {{26, 102, 51, 128}, {75, 73, 117, 159}, {10, 41, 20, 51}}},
    {18,
     {{18, 72, 36, 90}, {72, 61, 111, 144}, {7, 29, 14, 36}},
     {{26, 102, 51, 128}, {75, 73, 117, 159}, {10, 41, 20, 51}}},
    {19,
     {{8, 30, 15, 38}, {68, 45, 103, 123}, {3, 12, 6, 15}},
     {{0, 0, 0, 0}, {65, 33, 97, 108}, {0, 0, 0, 0}}},
    {20,
     {{71, 99, 116, 179}, {93, 71, 143, 179}, {93, 72, 143, 179}},
     {{79, 129, 131, 255}, {96, 83, 149, 194}, {96, 84, 149, 194}}},
    {21,
     {{115, 84, 176, 217}, {110, 66, 167, 194}, {110, 66, 167, 194}},
     {{107, 54, 161, 179}, {107, 54, 161, 179}, {107, 54, 161, 179}}},
    {22,
     {{54, 27, 81, 90}, {86, 43, 129, 144}, {21, 11, 32, 36}},
     {{54, 27, 81, 90}, {86, 43, 129, 144}, {21, 11, 32, 36}}},
    {23,
     {{53, 27, 80, 89}, {86, 43, 129, 143}, {86, 43, 129, 143}},
     {{53, 27, 80, 89}, {86, 43, 129, 143}, {86, 43, 129, 143}}},
    {24,
     {{62, 57, 96, 128}, {89, 55, 135, 159}, {24, 23, 38, 51}},
     {{54, 27, 81, 90}, {86, 43, 129, 144}, {21, 11, 32, 36}}},
    {25,
     {{61, 57, 95, 127}, {89, 55, 135, 158}, {89, 55, 135, 158}},
     {{53, 27, 80, 89}, {86, 43, 129, 143}, {86, 43, 129, 143}}},
    {26,
     {{81, 104, 160, 255}, {117, 94, 181, 230}, {117, 95, 181, 230}},
     {{5, 28, 84, 255}, {66, 43, 130, 255}, {66, 44, 130, 255}}},
    {27,
     {{133, 156, 212, 255}, {117, 94, 181, 230}, {117, 95, 181, 230}},
     {{133, 156, 212, 255}, {117, 94, 181, 230}, {117, 95, 181, 230}}},
};

constexpr auto size = 8;
constexpr auto everywhere = Rect {0.0, 0.0, size, size};
constexpr auto leftHalf = Rect {0.0, 0.0, 4.0, size};
constexpr auto red = Rgba8 {255, 0, 0, 255};
constexpr auto green = Rgba8 {0, 255, 0, 255};
constexpr auto blue = Rgba8 {0, 0, 255, 255};
constexpr auto halfRed = Rgba8 {128, 0, 0, 128};
constexpr auto quarterRed = Rgba8 {64, 0, 0, 64};
constexpr auto nothing = Rgba8 {};

void useRed(ColorCanvas& canvas)
{
    canvas.setFillColor(1.0, 0.0, 0.0);
}

void useGreen(ColorCanvas& canvas)
{
    canvas.setFillColor(0.0, 1.0, 0.0);
}

void clipToRect(ColorCanvas& canvas, const Rect& rect)
{
    auto path = Path {};
    path.addRect(rect);
    canvas.clip(path);
}

ColorCanvas blueCanvas(BlendMode mode)
{
    auto canvas = ColorCanvas {size, size};
    canvas.setFillColor(0.0, 0.0, 1.0);
    canvas.fillRect(everywhere);
    canvas.setBlendMode(mode);
    return canvas;
}

Rgba8 pixelOf(const ColorCanvas& canvas, int x)
{
    return canvas.getBitmap().at(x, size / 2);
}

bool sameBytes(const ColorCanvas& a, const ColorCanvas& b)
{
    return a.getBitmap().pixels == b.getBitmap().pixels;
}

Rgba8 composite(BlendMode mode,
                BitmapAlpha bitmapAlpha,
                double alpha,
                double clippedHeight)
{
    auto canvas = ColorCanvas {size, size, bitmapAlpha};
    canvas.setBlendMode(BlendMode::copy);
    canvas.setFillColor(0.6, 0.3, 0.9, 0.7);
    canvas.fillRect(everywhere);

    if (clippedHeight > 0.0)
        clipToRect(canvas, {0.0, 0.0, size, clippedHeight});

    canvas.setBlendMode(mode);
    canvas.setAlpha(alpha);
    canvas.beginLayer();
    canvas.setFillColor(0.2, 0.8, 0.4, 0.5);
    canvas.fillRect(everywhere);
    canvas.endLayer();
    return canvas.getBitmap().at(1, size - 2);
}

void checkComposited(BlendMode mode, BitmapAlpha alpha, const Composited& expected)
{
    check(composite(mode, alpha, 1.0, 0.0) == expected.whole);
    check(composite(mode, alpha, 1.0, 1.398) == expected.clipped);
    check(composite(mode, alpha, 0.4, 0.0) == expected.faded);
}

auto tBytes = nano::test("Canvas/Layer/bytesOfEveryMode") = []
{
    for (const auto& recorded: recordedModes)
    {
        auto mode = *blendModeNamed(recorded.mode);
        checkComposited(mode, BitmapAlpha::premultiplied, recorded.premultiplied);
        checkComposited(mode, BitmapAlpha::ignored, recorded.alphaIgnored);
    }
};

auto tBurnTies = nano::test("Canvas/Layer/burnTies") = []
{
    auto burn = [](Rgba8 destination, Rgba8 source)
    {
        return blendLayer(
            destination, source, 255, ClipEdges::hard, BlendMode::colorBurn);
    };

    check(burn({116, 103, 151, 210}, {204, 84, 246, 255})
          == Rgba8 {128, 0, 192, 255});
    check(burn({4, 4, 15, 25}, {102, 34, 82, 255}) == Rgba8 {64, 0, 68, 255});
    check(burn({45, 38, 161, 255}, {176, 90, 204, 255}) == Rgba8 {0, 0, 138, 255});
};

auto tStateInside = nano::test("Canvas/Layer/stateInside") = []
{
    auto canvas = blueCanvas(BlendMode::copy);
    canvas.setAlpha(0.5);
    useRed(canvas);
    canvas.beginLayer();
    check(canvas.getAlpha() == 1.0);
    check(canvas.getBlendMode() == BlendMode::normal);
    canvas.fillRect(everywhere);
    canvas.setAlpha(0.25);
    canvas.setBlendMode(BlendMode::multiply);
    useGreen(canvas);
    clipToRect(canvas, leftHalf);
    check(pixelOf(canvas, 1) == blue, "open layers are not in the bitmap");
    canvas.endLayer();

    check(canvas.getAlpha() == 0.5);
    check(canvas.getBlendMode() == BlendMode::copy);
    check(canvas.getClipCoverage().at(6, 1) == 255);
    check(pixelOf(canvas, 1) == halfRed);

    canvas.setAlpha(1.0);
    canvas.fillRect(leftHalf);
    check(pixelOf(canvas, 1) == red, "the colour is restored");
};

auto tUnbalanced = nano::test("Canvas/Layer/unbalancedSaves") = []
{
    auto extraSave = ColorCanvas {size, size};
    useRed(extraSave);
    extraSave.setAlpha(0.5);
    extraSave.beginLayer();
    extraSave.save();
    extraSave.fillRect(everywhere);
    extraSave.endLayer();
    check(pixelOf(extraSave, 1) == red, "endLayer restores one state only");
    check(extraSave.getAlpha() == 1.0);

    auto extraRestore = ColorCanvas {size, size};
    useRed(extraRestore);
    extraRestore.setAlpha(0.5);
    extraRestore.beginLayer();
    useGreen(extraRestore);
    extraRestore.restore();
    extraRestore.fillRect(everywhere);
    extraRestore.endLayer();
    check(pixelOf(extraRestore, 1) == quarterRed,
          "a restore inside brings the outer state into the layer");

    auto noLayer = ColorCanvas {size, size};
    useRed(noLayer);
    noLayer.save();
    useGreen(noLayer);
    noLayer.endLayer();
    noLayer.fillRect(everywhere);
    check(pixelOf(noLayer, 1) == red, "endLayer alone restores");
};

auto tEmptyPixels = nano::test("Canvas/Layer/emptyPixels") = []
{
    for (auto mode: {BlendMode::copy,
                     BlendMode::sourceIn,
                     BlendMode::sourceOut,
                     BlendMode::destinationIn,
                     BlendMode::destinationAtop})
    {
        auto canvas = blueCanvas(mode);
        clipToRect(canvas, {0.0, 0.0, 6.0, size});
        canvas.beginLayer();
        canvas.endLayer();
        check(pixelOf(canvas, 5) == nothing, "within the clip they count");
        check(pixelOf(canvas, 6) == blue);
    }

    auto normal = blueCanvas(BlendMode::normal);
    normal.beginLayer();
    normal.endLayer();
    check(pixelOf(normal, 5) == blue);
};

auto tLayerRect = nano::test("Canvas/Layer/rectGrowsToWholePixels") = []
{
    auto changed = [](const Rect& rect)
    {
        auto canvas = blueCanvas(BlendMode::clear);
        canvas.beginLayer(rect);
        canvas.endLayer();
        auto count = 0;

        for (const auto& pixel: canvas.getBitmap().pixels)
            count += pixel == nothing ? 1 : 0;

        return count;
    };

    check(changed({2.0, 3.0, 4.0, 2.0}) == 8);
    check(changed({2.3, 3.4, 4.0, 2.0}) == 15);
    check(changed({6.0, 5.0, -4.0, -2.0}) == 8);
    check(changed({2.0, 3.0, 0.0, 2.0}) == 0);
    check(changed({2.5, 3.5, 0.0, 0.0}) == 1);
    check(changed({-5.0, -5.0, 8.0, 8.0}) == 9);
    check(changed({40.0, 40.0, 5.0, 5.0}) == 0);
    check(changed({-1e300, -1e300, 2e300, 2e300}) == size * size);
};

auto tClipsApart = nano::test("Canvas/Layer/clipsThatMissHoldNoPixels") = []
{
    auto cleared = [](const Rect& first, const Rect& second)
    {
        auto canvas = blueCanvas(BlendMode::copy);
        canvas.save();
        canvas.save();
        clipToRect(canvas, first);
        clipToRect(canvas, second);
        canvas.beginLayer();
        canvas.restore();
        canvas.endLayer();
        auto count = 0;

        for (const auto& pixel: canvas.getBitmap().pixels)
            count += pixel == nothing ? 1 : 0;

        return count;
    };

    check(cleared({0.0, 0.0, 2.5, 8.0}, {2.25, 0.0, 4.0, 8.0}) == 8);
    check(cleared({0.0, 0.0, 2.5, 8.0}, {2.5, 0.0, 4.0, 8.0}) == 0, "touching");
    check(cleared({0.0, 0.0, 2.5, 8.0}, {2.75, 0.0, 4.0, 8.0}) == 0);
    check(cleared({0.0, 0.0, 8.0, 2.5}, {0.0, 5.5, 8.0, 2.0}) == 0);
};

auto tClipOnce = nano::test("Canvas/Layer/clipAppliesOnComposite") = []
{
    auto canvas = ColorCanvas {size, size};
    useRed(canvas);
    clipToRect(canvas, {0.0, 0.0, 4.5, size});
    canvas.beginLayer();
    canvas.fillRect(everywhere);
    canvas.fillRect(everywhere);
    canvas.endLayer();
    check(pixelOf(canvas, 3) == red);
    check(pixelOf(canvas, 4) == Rgba8 {127, 0, 0, 127});
    check(pixelOf(canvas, 5) == nothing);
};

auto tNested = nano::test("Canvas/Layer/nested") = []
{
    auto canvas = ColorCanvas {size, size};
    useRed(canvas);
    canvas.setAlpha(0.5);
    canvas.beginLayer();
    canvas.setAlpha(0.5);
    canvas.beginLayer(leftHalf);
    canvas.fillRect(everywhere);
    canvas.endLayer();
    canvas.endLayer();
    check(pixelOf(canvas, 1) == quarterRed);
    check(pixelOf(canvas, 5) == nothing);
};

auto tShading = nano::test("Canvas/Layer/gradientsAndGlyphsDrawTheSame") = []
{
    auto stops = Vector<GradientStop> {};
    stops.add({0.0, 0.2, 0.0, 1.0, 1.0});
    stops.add({1.0, 1.0, 0.3, 0.0, 0.4});

    auto glyph = Path {};
    glyph.addEllipse({100.0, 0.0, 1100.0, 1100.0});

    auto draw = [&](ColorCanvas& canvas)
    {
        canvas.drawLinearGradient(stops, {1.0, 1.0}, {30.0, 25.0}, {true, true}, {});
        auto style = GlyphStyle {};
        style.size = 21.5;
        style.smoothing = true;
        canvas.setFillColor(1.0, 1.0, 1.0);
        canvas.fillGlyph(glyph, style, {9.4, 9.0});
    };

    auto layered = ColorCanvas {32, 32};
    layered.beginLayer({5.3, 6.2, 20.0, 19.0});
    draw(layered);
    layered.endLayer();

    auto direct = ColorCanvas {32, 32};
    clipToRect(direct, {5.0, 6.0, 21.0, 20.0});
    draw(direct);
    check(sameBytes(layered, direct));
};

struct Recording
{
    Vector<Scene> scenes;
    Records records;
};

std::optional<Recording> loadRecording(const std::string& test,
                                       const std::string& name)
{
    auto directory =
        dataDirectory("EACP_CANVAS_HELDOUT_DIR", EACP_CANVAS_HELDOUT_DIR);
    auto recording = Recording {};

    if (directory)
        recording = {readScenes(*directory / (name + ".txt")),
                     readRecords(*directory / (name + ".bin"))};

    if (!recording.scenes.empty() && !recording.records.empty())
        return recording;

    reportSkipped(test,
                  "no " + name + ".txt and " + name
                      + ".bin; set EACP_CANVAS_HELDOUT_DIR");
    return std::nullopt;
}

void checkExactCoverage(const std::string& test,
                        const std::string& name,
                        const std::string& root,
                        int minimumPixelsPerMode)
{
    auto recording = loadRecording(test, name);

    if (!recording)
        return;

    for (const auto& recorded: recordedModes)
    {
        auto group = root + "/" + std::to_string(recorded.mode);
        auto result = compareExactCoverage(
            recording->scenes, recording->records, group, root + "/", root + "cov/");
        checkResult(result, {group, true, 0, 0, "pixels of exact coverage"});
        check(result.pixels >= minimumPixelsPerMode);
    }
}

auto tProbe = nano::test("Canvas/Layer/probe") = []
{ checkExactCoverage("Canvas/Layer/probe", "l1-probe1", "lp", 12'500); };

auto tHeldOut = nano::test("Canvas/Layer/heldOut") = []
{ checkExactCoverage("Canvas/Layer/heldOut", "l1-heldout2", "lh", 91'300); };

auto tHeldOutGradients = nano::test("Canvas/Layer/heldOutGradients") = []
{
    if (auto recording =
            loadRecording("Canvas/Layer/heldOutGradients", "l1-heldout2"))
        checkExpectation(recording->scenes,
                         recording->records,
                         {"lhgradient", false, 2, 2, "gradient near ties"});
};
} // namespace CanvasLayerTests
