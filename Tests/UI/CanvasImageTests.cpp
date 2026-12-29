#include "CanvasPaintFixture.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>

using namespace nano;

namespace CanvasImageTests
{
using namespace CanvasPaintTests;

namespace
{
// In 8-bit steps: a sampled colour is rounded to bytes before its alpha and the clip
// apply, once more than a fill's.
constexpr auto imageTolerance = 2;

// For sharp images at any fraction of a pixel.
constexpr auto swiftShaderImageTolerance = 7;

// For reduced images, whose mip level only the normal renderer leaves to the device.
constexpr auto llvmpipeImageTolerance = 7;
constexpr auto llvmpipePileTolerance = 6;

int imageToleranceHere()
{
    if (isOnSwiftShader())
        return swiftShaderImageTolerance;

    return isOnLlvmpipe() ? llvmpipeImageTolerance : imageTolerance;
}

constexpr auto pictureWidth = 32;
constexpr auto pictureHeight = 24;
const auto wholePicture = Rect {0.f, 0.f, pictureWidth, pictureHeight};
const auto pictureArea = Rect {3.f, 2.f, pictureWidth, pictureHeight};
const auto contentBounds = Rect {10.f, 20.f, 60.f, 50.f};

// Sharp, coloured and, unless `isOpaque`, of many alphas.
eacp::Graphics::Image makePicture(bool isOpaque = false)
{
    auto image = eacp::Graphics::Image {pictureWidth, pictureHeight};

    for (auto y = 0; y < pictureHeight; ++y)
    {
        for (auto x = 0; x < pictureWidth; ++x)
        {
            auto red = (float) ((x * 7 + y * 3) % 11) / 10.f;
            auto green = (x / 4 + y / 3) % 2 == 0 ? 0.9f : 0.1f;
            auto blue = (float) y / pictureHeight;
            auto alpha = isOpaque ? 1.f : (float) ((x + y * 5) % 9) / 8.f;
            image.set(x, y, {red, green, blue, alpha});
        }
    }

    return image;
}

eacp::Graphics::Image makeSolid(const Color& colour)
{
    auto image = eacp::Graphics::Image {pictureWidth, pictureHeight};

    for (auto y = 0; y < pictureHeight; ++y)
        for (auto x = 0; x < pictureWidth; ++x)
            image.set(x, y, colour);

    return image;
}

struct Pictures
{
    ImageCache cache;
    ImageRef translucent = cache.get(makePicture());
    ImageRef opaque = cache.get(makePicture(true));
    ImageRef black = cache.get(makeSolid(Color::black()));
};

using DrawPicture = std::function<void(UI::Graphics&, const ImageRef&)>;

eacp::Graphics::Image renderPicture(const DrawPicture& draw,
                                    const ImageRef& image,
                                    float scale,
                                    bool onCanvas)
{
    auto fixture = Fixture {[&](UI::Graphics& g) { draw(g, image); }, onCanvas};
    fixture.content.setBounds(contentBounds);
    return fixture.render(scale);
}

struct PictureDifference
{
    int whole = 0;
    // Where a cut leaves part of a pixel on either renderer.
    int atCuts = 0;
};

bool isPartlyBlack(const Color& onWhite)
{
    return onWhite.r > 0.001f && onWhite.r < 0.999f;
}

PictureDifference
    pictureDifference(const DrawPicture& draw, const ImageRef& image, float scale)
{
    auto expected = renderPicture(draw, image, scale, false);
    auto actual = renderPicture(draw, image, scale, true);

    return {.whole = Testing::largestDifference(expected, actual)};
}

// `draw` draws nothing but the image it is given, as it is.
PictureDifference
    cutPictureDifference(const DrawPicture& draw, const ImageRef& image, float scale)
{
    auto pictures = Pictures {};
    auto expected = renderPicture(draw, image, scale, false);
    auto actual = renderPicture(draw, image, scale, true);
    auto expectedShape = renderPicture(draw, pictures.black, scale, false);
    auto actualShape = renderPicture(draw, pictures.black, scale, true);
    auto difference = PictureDifference {};

    check(inkedPixels(expectedShape) > 0, "the scene draws something");

    for (auto y = 0; y < expected.height(); ++y)
    {
        for (auto x = 0; x < expected.width(); ++x)
        {
            auto p = expected.at(x, y);
            auto q = actual.at(x, y);
            auto largest = std::max(
                {std::abs(p.r - q.r), std::abs(p.g - q.g), std::abs(p.b - q.b)});
            auto steps = (int) std::lround(largest * 255.f);
            auto isCut = isPartlyBlack(expectedShape.at(x, y))
                         || isPartlyBlack(actualShape.at(x, y));
            auto& kind = isCut ? difference.atCuts : difference.whole;
            kind = std::max(kind, steps);
        }
    }

    return difference;
}

// The canvas takes the exact area a rounded corner covers of a pixel, the normal
// renderer a distance from the pixel's centre.
constexpr auto cornerTolerance = 26;

struct Allowed
{
    int whole = imageTolerance;
    bool hasRoundCut = false;
};

void checkPicture(std::string_view name,
                  const DrawPicture& draw,
                  const Allowed& allowed = {})
{
    auto pictures = Pictures {};
    auto allowedWhole = std::max(allowed.whole, imageToleranceHere());

    for (const auto& image: {pictures.translucent, pictures.opaque})
    {
        for (auto scale: {1.f, 2.f})
        {
            auto difference = allowed.hasRoundCut
                                  ? cutPictureDifference(draw, image, scale)
                                  : pictureDifference(draw, image, scale);
            auto measured =
                Strings::concat(name,
                                image == pictures.opaque ? " opaque" : "",
                                " at scale ",
                                std::to_string((int) scale),
                                ": differs by ",
                                std::to_string(difference.whole),
                                ", at cuts by ",
                                std::to_string(difference.atCuts));
            check(difference.whole <= allowedWhole, measured);
            check(difference.atCuts <= cornerTolerance, measured);
        }
    }
}
} // namespace

auto tPlaces = test("CanvasImage/placesAndSizesLookAsOnTheNormalRenderer") = []
{
    if (!hasDevice())
        return;

    struct Place
    {
        std::string_view name;
        Rect destination;
    };

    for (const auto& [name, destination]:
         Vector<Place> {{"unscaled", pictureArea},
                        {"at a fraction", {3.3f, 2.7f, pictureWidth, pictureHeight}},
                        {"at a half", {3.5f, 2.5f, pictureWidth, pictureHeight}},
                        {"enlarged", {1.f, 2.f, 55.f, 44.f}},
                        {"enlarged at a fraction", {1.2f, 2.9f, 53.7f, 41.3f}},
                        {"halved", {5.f, 5.f, 16.f, 12.f}},
                        {"reduced", {5.3f, 5.8f, 10.9f, 7.3f}},
                        {"reduced to a few pixels", {5.f, 5.f, 3.f, 2.f}},
                        {"stretched one way", {2.f, 3.f, 50.f, 6.f}},
                        {"past the bounds", {-20.f, -9.f, 100.f, 90.f}},
                        {"a sliver", {4.4f, 3.f, 0.4f, 30.f}}})
    {
        auto draw = [area = destination](UI::Graphics& g, const ImageRef& image)
        { g.drawImage(image, area); };
        checkPicture(name, draw);
    }
};

auto tSources = test("CanvasImage/sourceRectsLookAsOnTheNormalRenderer") = []
{
    if (!hasDevice())
        return;

    for (const auto& source: Vector<Rect> {{4.f, 3.f, 20.f, 15.f},
                                           {4.4f, 3.7f, 9.1f, 6.3f},
                                           {30.f, 0.f, -28.f, 24.f},
                                           {-10.f, -6.f, 52.f, 36.f},
                                           {8.5f, 7.5f, 0.f, 0.f},
                                           {90.f, 90.f, 9.f, 9.f}})
    {
        auto draw = [&](UI::Graphics& g, const ImageRef& image)
        { g.drawImage(image, source, {2.f, 3.f, 40.f, 30.f}); };
        checkPicture(Strings::concat("source ", std::to_string(source.x)), draw);
    }
};

auto tStyles = test("CanvasImage/tintMixAndOpacityLookAsOnTheNormalRenderer") = []
{
    if (!hasDevice())
        return;

    auto styles = Vector<ImageStyle> {};
    styles.add({.opacity = 0.5f});
    styles.add({.tint = {0.9f, 0.4f, 0.1f, 1.f}});
    styles.add({.tint = {0.9f, 0.4f, 0.1f, 0.6f}, .opacity = 0.7f});
    styles.add({.mix = {0.1f, 0.2f, 0.9f, 0.4f}});
    styles.add({.mix = {0.1f, 0.2f, 0.9f, 1.f}, .opacity = 0.8f});
    styles.add({.tint = {0.5f, 1.f, 0.5f, 0.9f}, .mix = {1.f, 0.f, 0.f, 0.3f}});

    for (auto i = 0; i < styles.size(); ++i)
    {
        for (const auto& area: {pictureArea, Rect {1.5f, 2.2f, 44.f, 37.f}})
        {
            auto draw = [&](UI::Graphics& g, const ImageRef& image)
            { g.drawImage(image, area, styles[i]); };
            checkPicture(Strings::concat("style ", std::to_string(i)), draw);
        }
    }
};

auto tStrongTint = test("CanvasImage/aTintPastWhiteLooksAsOnTheNormalRenderer") = []
{
    if (!hasDevice())
        return;

    // The tint multiplies the last bit of the two samples it is given, too.
    constexpr auto alphaTint = 3.f;
    constexpr auto allowed = Allowed {.whole = 3};

    auto draw = [](UI::Graphics& g, const ImageRef& image)
    {
        g.drawImage(image,
                    {1.5f, 2.2f, 44.f, 37.f},
                    ImageStyle {.tint = {2.f, 1.f, 1.f, alphaTint}});
    };
    checkPicture("a strong tint", draw, allowed);
};

auto tCorners = test("CanvasImage/roundedCornersCutAsOnTheNormalRenderer") = []
{
    if (!hasDevice())
        return;

    constexpr auto allowed = Allowed {.hasRoundCut = true};

    auto cutBy = [](const RoundedRect& corners)
    {
        return [corners](UI::Graphics& g, const ImageRef& image)
        { g.drawImage(image, wholePicture, pictureArea, corners); };
    };
    checkPicture(
        "round corners", cutBy({pictureArea, CornerRadii::all(6.f)}), allowed);
    checkPicture(
        "corners of their own", cutBy({pictureArea, {2.f, 5.f, 9.f, 0.f}}), allowed);
    checkPicture("a circle",
                 cutBy({{7.f, 2.f, 24.f, 24.f}, CornerRadii::all(12.f)}),
                 allowed);
};

auto tClips = test("CanvasImage/clipsCutAsOnTheNormalRenderer") = []
{
    if (!hasDevice())
        return;

    auto inRect = [](UI::Graphics& g, const ImageRef& image)
    {
        g.reduceClipRegion({8.f, 6.f, 15.f, 11.f});
        g.drawImage(image, {1.2f, 2.9f, 53.7f, 41.3f});
    };
    checkPicture("a rect clip", inRect);

    auto inRounded = [](UI::Graphics& g, const ImageRef& image)
    {
        g.reduceClipRegion({8.f, 6.f, 25.f, 21.f}, CornerRadii::all(7.f));
        g.drawImage(image, {1.2f, 2.9f, 53.7f, 41.3f});
    };
    checkPicture("a rounded clip", inRounded, Allowed {.hasRoundCut = true});
};

auto tOrder = test("CanvasImage/imagesTextAndShapesKeepTheirOrder") = []
{
    if (!hasDevice())
        return;

    // For translucent pixels over each other, each of which can add to the rounding of
    // those below.
    constexpr auto pileTolerance = 3;
    auto allowed = isOnLlvmpipe() ? llvmpipePileTolerance : pileTolerance;

    auto pictures = Pictures {};
    auto draw = [&](UI::Graphics& g)
    {
        g.setColour({0.2f, 0.5f, 0.8f, 1.f});
        g.fillRect({0.f, 0.f, 40.f, 40.f});
        g.drawImage(pictures.translucent, {2.f, 2.f, 40.f, 30.f});
        g.setColour({0.8f, 0.1f, 0.1f, 0.5f});
        g.fillRect({10.f, 5.f, 30.f, 9.f});
        g.drawImage(pictures.opaque, {20.f, 10.f, 16.f, 12.f}, 0.6f);
        g.setColour(Color::black());
        g.setFont({.pointSize = 14.f});
        g.drawText("Image", Point {6.f, 30.f});
        g.drawImage(pictures.translucent, {25.f, 20.f, 30.f, 25.f});
        g.drawImage(pictures.black, {50.f, 40.f, 5.f, 5.f});
    };

    for (auto scale: {1.f, 2.f})
    {
        auto difference = routeDifference(draw, scale, contentBounds);
        check(difference <= allowed, std::to_string(difference));
    }
};

auto tBlendModes = test("CanvasImage/aSolidImageBlendsAsAFill") = []
{
    if (!hasDevice())
        return;

    auto pictures = Pictures {};
    auto colour = Color {0.2f, 0.6f, 1.f};
    auto solid = pictures.cache.get(makeSolid(colour));
    auto area = Rect {4.f, 5.f, 40.f, 30.f};

    for (auto mode: {BlendMode::multiply,
                     BlendMode::copy,
                     BlendMode::destinationOut,
                     BlendMode::sourceIn,
                     BlendMode::luminosity})
    {
        auto drawWith = [&](const Draw& drawSource)
        {
            auto draw = [&, mode](UI::Graphics& g)
            {
                g.setColour({0.9f, 0.5f, 0.1f});
                g.fillRect({0.f, 0.f, 25.f, 25.f});
                g.setBlendMode(mode);
                drawSource(g);
            };
            auto fixture = Fixture {draw};
            fixture.content.setBounds(contentBounds);
            return fixture.render();
        };
        auto drawFill = [&](UI::Graphics& g)
        {
            g.setColour(colour);
            g.fillRect(area);
        };
        auto drawSolid = [&](UI::Graphics& g) { g.drawImage(solid, area); };

        auto difference =
            Testing::largestDifference(drawWith(drawFill), drawWith(drawSolid));
        check(difference <= routeTolerance,
              Strings::concat("mode ",
                              std::to_string((int) mode),
                              " differs by ",
                              std::to_string(difference)));
    }
};

auto tRedraw = test("CanvasImage/anImageLetGoAfterPaintingStillShows") = []
{
    if (!hasDevice())
        return;

    auto released = std::weak_ptr<const ImageTexture> {};
    auto draw = [&](UI::Graphics& g)
    {
        auto cache = ImageCache {};
        auto picture = cache.get(makePicture(true));
        released = picture;
        g.drawImage(picture, {2.f, 3.f, 45.f, 40.f});
    };
    auto fixture = Fixture {draw};
    fixture.content.setBounds(contentBounds);

    auto first = fixture.render();
    check(inkedPixels(first) > 0);
    check(released.expired(), "the canvas lets go of what it has shown");

    check(Testing::largestDifference(first, fixture.render()) == 0);
    check(fixture.content.paints == 1, "shown again without a repaint");
};

auto tBadInput = test("CanvasImage/badRectsDrawNothing") = []
{
    if (!hasDevice())
        return;

    constexpr auto nan = std::numeric_limits<float>::quiet_NaN();
    constexpr auto infinity = std::numeric_limits<float>::infinity();
    auto pictures = Pictures {};
    auto good = Rect {2.f, 2.f, 20.f, 20.f};

    auto draw = [&](UI::Graphics& g)
    {
        const auto& image = pictures.black;
        g.drawImage(nullptr, good);
        g.drawImage(image, good, 0.f);

        for (const auto& bad: {Rect {nan, 2.f, 20.f, 20.f},
                               Rect {2.f, 2.f, infinity, 20.f},
                               Rect {-infinity, 2.f, 20.f, 20.f}})
        {
            g.drawImage(image, bad);
            g.drawImage(image, bad, good);
        }

        g.drawImage(image, {2.f, 2.f, 0.f, 20.f});
        g.drawImage(image, {22.f, 2.f, -20.f, 20.f});
        g.drawImage(image, {1e30f, 2.f, 1e30f, 20.f});
    };

    check(inkedPixels(Fixture {draw}.render()) == 0);
};
} // namespace CanvasImageTests
