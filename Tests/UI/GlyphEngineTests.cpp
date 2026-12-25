#include "Common.h"

#include <eacp/TestSupport/Pixels.h>

#include <NanoTest/NanoTest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

using namespace nano;
using namespace eacp;
using namespace eacp::UI;
using namespace eacp::Testing;

namespace GlyphEngineTests
{
namespace
{
using Text::GlyphEngine;

constexpr auto retina = 2.f;
constexpr auto hostSize = 200.f;

const auto sample = std::string {"Hamburg 0123 fjord"};

bool canvasIsSupported()
{
    return Text::supportsGlyphEngine(GlyphEngine::Canvas);
}

struct RestorableHost final : ComponentHost
{
    using ComponentHost::deviceRestored;
};

struct Words final : Component
{
    void paint(UI::Graphics& g) override
    {
        g.setColour(Color::black());
        g.drawText(sample, {4.f, 20.f});
    }
};

struct LayeredWords final : Component
{
    LayeredWords()
        : layer(*this)
    {
        layer.setBounds({0.f, 0.f, 180.f, 30.f});
        layer.onPaint = [this](UI::Graphics& g)
        {
            g.setColour(Color::black());
            g.drawText(sample, {4.f, 20.f});
        };
    }

    void paint(UI::Graphics& g) override { g.drawLayer(layer); }

    Layer layer;
};

struct WordsAsLayerContent final : Component
{
    WordsAsLayerContent()
        : layer(*this)
    {
        addAndMakeVisible(words);
        words.setBounds({0.f, 0.f, 180.f, 30.f});
        layer.setBounds({0.f, 0.f, 180.f, 30.f});
        layer.setContent(&words);
    }

    void paint(UI::Graphics& g) override { g.drawLayer(layer); }

    Words words;
    Layer layer;
};

struct Shapes final : Component
{
    Shapes()
    {
        auto path = GPUWidgets::Path {};
        path.moveTo({4.f, 4.f});
        path.lineTo({60.f, 12.f});
        path.lineTo({20.f, 40.f});
        path.close();
        shape.setPath(path);
    }

    void paint(UI::Graphics& g) override
    {
        g.setColour(red);
        g.fillPath(shape);
        g.setColour(blue);
        g.fillRoundedRect({80.f, 5.f, 60.f, 30.f}, 6.f);
    }

    PathShape shape {*this};
};

struct Tree
{
    explicit Tree(GlyphEngine engine = GlyphEngine::Platform)
    {
        host.setGlyphEngine(engine);
        settle(host, root, hostSize);

        root.addAndMakeVisible(words);
        root.addAndMakeVisible(layered);
        root.addAndMakeVisible(content);
        root.addAndMakeVisible(shapes);

        words.setBounds({10.f, 5.f, 180.f, 30.f});
        layered.setBounds({10.f, 45.f, 180.f, 30.f});
        content.setBounds({10.f, 85.f, 180.f, 30.f});
        shapes.setBounds({10.f, 130.f, 180.f, 50.f});
    }

    eacp::Graphics::Image render() { return host.renderToImage(retina); }

    Component root;
    Words words;
    LayeredWords layered;
    WordsAsLayerContent content;
    Shapes shapes;
    RestorableHost host;
};

bool samePixels(const eacp::Graphics::Image& a, const eacp::Graphics::Image& b)
{
    return imagesNear(a, b, 0.f);
}

eacp::Graphics::Image crop(const eacp::Graphics::Image& image, const Rect& area)
{
    auto cropped =
        eacp::Graphics::Image {(int) (area.w * retina), (int) (area.h * retina)};

    for (auto y = 0; y < cropped.height(); ++y)
        for (auto x = 0; x < cropped.width(); ++x)
            cropped.set(
                x,
                y,
                image.at(x + (int) (area.x * retina), y + (int) (area.y * retina)));

    return cropped;
}

bool samePixelsIn(const Component& component,
                  const eacp::Graphics::Image& a,
                  const eacp::Graphics::Image& b)
{
    return samePixels(crop(a, component.getBounds()),
                      crop(b, component.getBounds()));
}

eacp::Graphics::Image withoutText(const Tree& tree, eacp::Graphics::Image image)
{
    auto textAreas = std::array {
        tree.words.getBounds(), tree.layered.getBounds(), tree.content.getBounds()};

    for (const auto& area: textAreas)
        for (auto y = area.y * retina; y < area.bottom() * retina; ++y)
            for (auto x = area.x * retina; x < area.right() * retina; ++x)
                image.set((int) x, (int) y, Color::white());

    return image;
}

int countFarPixels(const eacp::Graphics::Image& a, const eacp::Graphics::Image& b)
{
    constexpr auto farInBytes = 8;
    auto total = 0;

    for (auto y = 0; y < a.height(); ++y)
        for (auto x = 0; x < a.width(); ++x)
            if (std::abs(a.at(x, y).r - b.at(x, y).r) * 255.f > farInBytes)
                ++total;

    return total;
}
} // namespace

auto tDefaultEngine = test("GlyphEngine/thePlatformEngineIsTheDefault") = []
{
    auto host = ComponentHost {};

    check(host.getGlyphEngine() == GlyphEngine::Platform);

    host.setGlyphEngine(GlyphEngine::Canvas);

    check(host.getGlyphEngine() == GlyphEngine::Canvas);
};

auto tOnlyTextChanges = test("GlyphEngine/onlyTextDiffersUnderCanvas") = []
{
    if (!hasDevice() || !canvasIsSupported())
        return;

    auto platformTree = Tree {};
    auto canvasTree = Tree {GlyphEngine::Canvas};
    auto platform = platformTree.render();
    auto canvas = canvasTree.render();

    check(!samePixelsIn(platformTree.words, platform, canvas));
    check(!samePixelsIn(platformTree.layered, platform, canvas));
    check(!samePixelsIn(platformTree.content, platform, canvas));
    check(samePixels(withoutText(platformTree, platform),
                     withoutText(canvasTree, canvas)));

    if (!Platform::isApple())
        return;

    constexpr auto smoothedCurveNotch = 47;
    constexpr auto notchPixelsPerLine = 12;
    constexpr auto notchPixels = 3 * notchPixelsPerLine;
    const auto worst = largestDifference(platform, canvas);
    const auto farPixels = countFarPixels(platform, canvas);

    check(worst <= smoothedCurveNotch && farPixels <= notchPixels,
          "worst difference " + std::to_string(worst) + ", "
              + std::to_string(farPixels) + " pixels far off");
};

auto tSwitchMidLife = test("GlyphEngine/aSwitchMidLifeDrawsWhatAFreshHostDraws") = []
{
    if (!hasDevice())
        return;

    auto tree = Tree {};
    auto fresh = Tree {GlyphEngine::Canvas};

    auto original = tree.render();
    tree.host.setGlyphEngine(GlyphEngine::Canvas);

    check(samePixels(tree.render(), fresh.render()));

    tree.host.setGlyphEngine(GlyphEngine::Platform);

    check(samePixels(tree.render(), original));
};

auto tLayersFollow = test("GlyphEngine/onlyAChangeRendersLayersAgain") = []
{
    if (!hasDevice())
        return;

    auto tree = Tree {};
    tree.render();

    tree.host.setGlyphEngine(GlyphEngine::Platform);
    tree.render();

    check(tree.host.getLastRenderedLayerCount() == 0);

    tree.host.setGlyphEngine(GlyphEngine::Canvas);
    tree.render();

    check(tree.host.getLastRenderedLayerCount() == 2);

    tree.render();

    check(tree.host.getLastRenderedLayerCount() == 0);
};

auto tDetachedLayer = test("GlyphEngine/aLayerAwayDuringTheSwitchFollowsIt") = []
{
    if (!hasDevice())
        return;

    auto tree = Tree {};
    auto fresh = Tree {GlyphEngine::Canvas};

    tree.render();
    tree.root.removeChildComponent(tree.layered);
    tree.content.setVisible(false);
    tree.host.setGlyphEngine(GlyphEngine::Canvas);
    tree.render();
    tree.root.addAndMakeVisible(tree.layered);
    tree.content.setVisible(true);

    check(samePixels(tree.render(), fresh.render()));
};

auto tDeviceRestore = test("GlyphEngine/theEngineOutlivesADeviceRestore") = []
{
    if (!hasDevice())
        return;

    auto tree = Tree {GlyphEngine::Canvas};
    auto before = tree.render();

    tree.host.deviceRestored();

    check(samePixels(tree.render(), before));
};

auto tMeasuring = test("GlyphEngine/textMeasuresAsWideUnderEitherEngine") = []
{
    auto platform = ComponentHost {};
    auto canvas = ComponentHost {};
    auto switched = ComponentHost {};
    canvas.setGlyphEngine(GlyphEngine::Canvas);

    for (auto pointSize: {9.f, 13.f, 13.5f, 24.f})
    {
        auto font = platform.getFont();
        font.pointSize = pointSize;

        auto width = platform.measureText(sample, font);

        check(width > 0.f);
        check(canvas.measureText(sample, font) == width);
        check(switched.measureText(sample, font) == width);

        auto& sameEngine =
            switched.getGlyphEngine() == GlyphEngine::Canvas ? canvas : platform;

        check(switched.getAscent(font) == sameEngine.getAscent(font));
        check(switched.getDescent(font) == sameEngine.getDescent(font));
        check(switched.getLineHeight(font) == sameEngine.getLineHeight(font));

        switched.setGlyphEngine(switched.getGlyphEngine() == GlyphEngine::Canvas
                                    ? GlyphEngine::Platform
                                    : GlyphEngine::Canvas);
    }
};

auto tGlyphBounds = test("GlyphEngine/glyphsKeepTheirBoundsUnderEitherEngine") = []
{
    if (canvasIsSupported() && !Platform::isApple())
        return;

    auto platform = Text::TextRenderer {};
    auto canvas = Text::TextRenderer {};
    canvas.setGlyphEngine(GlyphEngine::Canvas);

    auto expected = Vector<Text::PlacedGlyph> {};
    auto found = Vector<Text::PlacedGlyph> {};
    platform.layoutInto(expected, sample, {3.25f, 20.f}, platform.getFont());
    canvas.layoutInto(found, sample, {3.25f, 20.f}, canvas.getFont());

    check(!expected.empty());
    check(std::ranges::equal(expected,
                             found,
                             [](const auto& a, const auto& b)
                             { return sameRect(a.destination, b.destination); }));
};

auto tUnsupported = test("GlyphEngine/anUnsupportedEngineDrawsAsPlatform") = []
{
    if (!hasDevice() || canvasIsSupported())
        return;

    auto platform = Tree {};
    auto canvas = Tree {GlyphEngine::Canvas};

    check(samePixels(platform.render(), canvas.render()));
};
} // namespace GlyphEngineTests
