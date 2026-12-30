#include "Common.h"
#include "ComputeCommon.h"

#include <eacp/CanvasGPU/ComputeCanvas.h>
#include <eacp/TestSupport/SoftwareAdapters.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

using namespace CanvasTesting;

// Images sampled under a transform against upright ones, fills of their outline and a
// reference in double precision.
namespace CanvasSampledTransformTests
{
using CanvasGPU::Backend;
using CanvasGPU::ComputeColorCanvas;
using CanvasGPU::CoverageLimits;
using CanvasGPU::SampledImage;
using CanvasGPU::TexelAlpha;

constexpr auto width = 160;
constexpr auto height = 120;

using Bytes = Vector<std::uint8_t>;
using Colour = Array<double, 4>;

bool canDraw(const std::string& test)
{
    if (!CanvasGPU::ComputeCanvas::hasDevice())
    {
        reportSkipped(test, "no GPU adapter");
        return false;
    }

    CanvasComputeCommon::requireAdapter();
    return true;
}

// One mip level, from the top left, red first.
struct Texels
{
    Texels(int widthToUse, int heightToUse)
        : width(widthToUse)
        , height(heightToUse)
    {
        bytes.resize(4 * width * height, 0);
    }

    std::uint8_t& at(int x, int y, int channel)
    {
        return bytes[4 * (y * width + x) + channel];
    }

    int clampedAt(double x, double y, int channel) const
    {
        auto column = (int) std::clamp(x, 0.0, width - 1.0);
        auto row = (int) std::clamp(y, 0.0, height - 1.0);
        return bytes[4 * (row * width + column) + channel];
    }

    int width;
    int height;
    Bytes bytes;
};

GPU::Texture textureOf(const Vector<Texels>& levels)
{
    auto bytes = Bytes {};

    for (const auto& level: levels)
        for (auto byte: level.bytes)
            bytes.add(byte);

    return GPU::Device::shared().makeTexture(
        {.width = levels[0].width,
         .height = levels[0].height,
         .format = GPU::TextureFormat::RGBA8Unorm,
         .mipLevels = levels.size()},
        bytes.data());
}

GPU::Texture textureOf(const Texels& texels)
{
    return textureOf(Vector<Texels> {texels});
}

Texels solidTexels(int side, const Array<int, 4>& colour)
{
    auto texels = Texels {side, side};

    for (auto i = 0; i < texels.bytes.size(); ++i)
        texels.bytes[i] = (std::uint8_t) colour[i % 4];

    return texels;
}

// Smooth colours of every alpha, premultiplied where asked.
Texels makePicture(int across, int down, bool isPremultiplied)
{
    auto texels = Texels {across, down};

    for (auto y = 0; y < down; ++y)
    {
        for (auto x = 0; x < across; ++x)
        {
            auto alpha = 255 - 5 * ((x + 2 * y) % 40);

            for (auto channel = 0; channel < 3; ++channel)
            {
                auto value = (x * (37 + 40 * channel) + y * 71 + 53) % 256;
                texels.at(x, y, channel) =
                    (std::uint8_t) (isPremultiplied ? value * alpha / 255 : value);
            }

            texels.at(x, y, 3) = (std::uint8_t) alpha;
        }
    }

    return texels;
}

SampledImage
    placed(const Rect& source, const Rect& destination, const Transform& transform)
{
    auto image = SampledImage {};
    image.source = source;
    image.destination = destination;
    image.transform = transform;
    return image;
}

// Turned clockwise on the screen, after `first`, to land around `centre`.
Transform turned(double degrees, const Transform& first, Point centre)
{
    auto angle = degrees * std::numbers::pi / 180.0;
    auto cosine = std::cos(angle);
    auto sine = std::sin(angle);
    auto turn = Transform {cosine, sine, -sine, cosine, centre.x, centre.y};
    return turn.after(first);
}

template <typename CanvasType>
void drawBackdrop(CanvasType& canvas)
{
    canvas.setFillColor(0.9, 0.35, 0.1, 0.85);
    canvas.fillRect({0, 0, 90, 80});
    canvas.setFillColor(0.1, 0.5, 0.9, 0.6);
    canvas.fillRect({40, 20, 110, 90});
}

Bytes drawOn(const GPU::Texture& texture, const SampledImage& image)
{
    auto canvas = ComputeColorCanvas {width, height, Backend::device};
    nano::check(canvas.drawSampled(texture, image));
    return bytesOf(canvas.getBitmap());
}

int largestDifference(const Bytes& a, const Bytes& b)
{
    auto largest = 0;

    for (auto i = 0; i < a.size(); ++i)
        largest = std::max(largest, std::abs(a[i] - b[i]));

    return largest;
}

void checkWithin(double actual, double limit, const std::string& what)
{
    nano::check(actual <= limit, what + ", off by " + std::to_string(actual));
}

int inkedCount(const Bytes& bytes)
{
    auto count = 0;

    for (auto i = 3; i < bytes.size(); i += 4)
        count += bytes[i] != 0 ? 1 : 0;

    return count;
}

constexpr auto alphaKinds =
    Array {TexelAlpha::straight, TexelAlpha::premultiplied, TexelAlpha::opaque};

auto tUpright = nano::test("Canvas/Compute/quick/deviceSampledUprightMaps") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceSampledUprightMaps"))
        return;

    auto page = textureOf(makePicture(48, 36, true));
    auto source = Rect {3, 2, 40, 30};

    for (auto alpha: alphaKinds)
    {
        auto check = [&](const Rect& destination,
                         const Transform& transform,
                         const Rect& mappedSource,
                         const Rect& mapped,
                         const std::string& what)
        {
            auto image = placed(source, destination, transform);
            auto direct = placed(mappedSource, mapped, {});
            image.texelAlpha = alpha;
            direct.texelAlpha = alpha;
            nano::check(drawOn(page, image) == drawOn(page, direct), what);
        };
        auto mirroredAcross = Rect {43, 2, -40, 30};
        auto mirroredDown = Rect {3, 32, 40, -30};

        check({5, 6, 40, 30}, {}, source, {5, 6, 40, 30}, "identity");
        check({5, 6, 40, 30},
              {1, 0, 0, 1, 7, 9},
              source,
              {12, 15, 40, 30},
              "whole pixels");
        check({4, 6, 40, 30},
              {1.5, 0, 0, 2.25, 7.5, 9.25},
              source,
              {13.5, 22.75, 60, 67.5},
              "scaled");
        check({4, 6, 40, 30},
              {-1.5, 0, 0, 2.25, 97.5, 9.25},
              mirroredAcross,
              {31.5, 22.75, 60, 67.5},
              "mirrored across");
        check({4, 6, 40, 30},
              {1, 0, 0, -1, 0, 80},
              mirroredDown,
              {4, 44, 40, 30},
              "mirrored down");
    }
};

// Texel (x, y) at (y, x), then each axis reversed where asked.
Texels transposed(const Texels& texels, bool reversesColumns, bool reversesRows)
{
    auto result = Texels {texels.height, texels.width};

    for (auto y = 0; y < texels.height; ++y)
        for (auto x = 0; x < texels.width; ++x)
            for (auto channel = 0; channel < 4; ++channel)
                result.at(reversesColumns ? texels.height - 1 - y : y,
                          reversesRows ? texels.width - 1 - x : x,
                          channel) = (std::uint8_t) texels.clampedAt(x, y, channel);

    return result;
}

auto tQuarterTurns =
    nano::test("Canvas/Compute/quick/deviceSampledQuarterTurns") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceSampledQuarterTurns"))
        return;

    // The order of the axes shows: llvmpipe rounds a filtered texel to 8 bits after
    // each, and WARP's sample moves by a hair, which can tip its rounding to a byte.
    auto limit = Testing::isOnLlvmpipe() ? 2.0 : Testing::isOnWarp() ? 1.0 : 0.0;
    auto picture = makePicture(48, 36, true);
    auto page = textureOf(picture);

    for (auto alpha: alphaKinds)
    {
        for (auto reversesColumns: {false, true})
        {
            for (auto reversesRows: {false, true})
            {
                auto rearranged =
                    textureOf(transposed(picture, reversesColumns, reversesRows));

                auto differenceAt = [&](const Rect& onScreen, double slant)
                {
                    auto down = (reversesRows ? -1.0 : 1.0) * onScreen.height;
                    auto across = (reversesColumns ? -1.0 : 1.0) * onScreen.width;
                    auto toScreen = Transform {
                        slant,
                        down,
                        across,
                        -slant,
                        onScreen.x + (reversesColumns ? onScreen.width : 0.0),
                        onScreen.y + (reversesRows ? onScreen.height : 0.0)};
                    auto image = placed({0, 0, 48, 36}, {0, 0, 1, 1}, toScreen);
                    auto upright = placed({0, 0, 36, 48}, onScreen, {});
                    image.texelAlpha = alpha;
                    upright.texelAlpha = alpha;
                    return largestDifference(drawOn(page, image),
                                             drawOn(rearranged, upright));
                };

                checkWithin(differenceAt({20, 30, 36, 48}, 0), 0, "whole texels");
                checkWithin(
                    differenceAt({20.3, 11.6, 90, 97}, 0), limit, "enlarged");
                checkWithin(differenceAt({20.5, 11.5, 90, 97}, 0),
                            limit,
                            "centres on edges");
                checkWithin(differenceAt({20.5, 31.5, 27, 31}, 1e-14),
                            limit,
                            "a turn's rounding error");
            }
        }
    }
};

Array<Point, 4> cornersOf(const Rect& rect, const Transform& transform)
{
    auto right = rect.x + rect.width;
    auto bottom = rect.y + rect.height;
    return {transform.apply({rect.x, rect.y}),
            transform.apply({right, rect.y}),
            transform.apply({right, bottom}),
            transform.apply({rect.x, bottom})};
}

// In the canvas's own coordinates, y pointing up.
Path outlineOf(const Array<Point, 4>& corners)
{
    auto path = Path {};
    path.moveTo({corners[0].x, height - corners[0].y});

    for (auto i = 1; i < corners.size(); ++i)
        path.lineTo({corners[i].x, height - corners[i].y});

    path.close();
    return path;
}

// The area of the unit square at (x, y) inside the corners.
double exactCoverage(const Array<Point, 4>& corners, int x, int y)
{
    auto polygon = Vector<Point> {};

    for (const auto& corner: corners)
        polygon.add({corner.x - x, corner.y - y});

    auto keep = [&](const auto& depthOf)
    {
        auto kept = Vector<Point> {};

        for (auto i = 0; i < polygon.size(); ++i)
        {
            auto from = polygon[i];
            auto to = polygon[(i + 1) % polygon.size()];
            auto fromDepth = depthOf(from);
            auto toDepth = depthOf(to);

            if (fromDepth >= 0.0)
                kept.add(from);

            if ((fromDepth >= 0.0) != (toDepth >= 0.0))
            {
                auto share = fromDepth / (fromDepth - toDepth);
                kept.add({std::lerp(from.x, to.x, share),
                          std::lerp(from.y, to.y, share)});
            }
        }

        polygon = kept;
    };
    keep([](const Point& point) { return point.x; });
    keep([](const Point& point) { return 1.0 - point.x; });
    keep([](const Point& point) { return point.y; });
    keep([](const Point& point) { return 1.0 - point.y; });

    auto doubled = 0.0;

    for (auto i = 0; i < polygon.size(); ++i)
    {
        auto from = polygon[i];
        auto to = polygon[(i + 1) % polygon.size()];
        doubled += from.x * to.y - from.y * to.x;
    }

    return std::abs(doubled) / 2.0;
}

double clampedWithin(double at, double start, double length, double inset)
{
    auto from = std::min(start, start + length) + inset;
    auto to = std::max(start, start + length) - inset;
    return from <= to ? std::clamp(at, from, to) : (from + to) / 2.0;
}

// Of 1, at texel coordinates of the largest level.
Colour linearSample(const Texels& texels, double x, double y)
{
    auto left = std::floor(x - 0.5);
    auto top = std::floor(y - 0.5);
    auto across = x - 0.5 - left;
    auto down = y - 0.5 - top;
    auto colour = Colour {};

    for (auto channel = 0; channel < 4; ++channel)
    {
        auto at = [&](int column, int row)
        { return texels.clampedAt(left + column, top + row, channel) / 255.0; };
        auto upper = std::lerp(at(0, 0), at(1, 0), across);
        auto lower = std::lerp(at(0, 1), at(1, 1), across);
        colour[channel] = std::lerp(upper, lower, down);
    }

    return colour;
}

// Premultiplied, tinted and mixed, as SampledImage says.
Colour inkOf(const Colour& texel, const SampledImage& image)
{
    auto isStraight = image.texelAlpha == TexelAlpha::straight;
    auto held = image.texelAlpha == TexelAlpha::opaque ? 1.0 : texel[3];
    auto alpha = std::clamp(held * image.tint[3], 0.0, 1.0);
    auto fade = isStraight ? alpha : (double) image.tint[3];
    auto ink = Colour {0.0, 0.0, 0.0, alpha};

    for (auto channel = 0; channel < 3; ++channel)
    {
        auto tinted = texel[channel] * image.tint[channel] * fade;
        auto mixed =
            std::lerp(tinted, image.mix[channel] * alpha, (double) image.mix[3]);
        ink[channel] = std::clamp(mixed, 0.0, alpha);
    }

    return ink;
}

struct ReferenceErrors
{
    double inside = 0.0;
    double edges = 0.0;
};

// In 255ths, over the backdrop, for a texture of one level or a scale of 1 or more.
ReferenceErrors errorsAgainstReference(const Texels& texels,
                                       const SampledImage& image)
{
    auto canvas = ComputeColorCanvas {width, height, Backend::device};
    drawBackdrop(canvas);
    auto backdrop = bytesOf(canvas.getBitmap());
    auto texture = textureOf(texels);
    nano::check(canvas.drawSampled(texture, image));
    auto drawn = bytesOf(canvas.getBitmap());

    const auto& source = image.source;
    const auto& destination = image.destination;
    const auto& map = image.transform;
    auto determinant = map.a * map.d - map.b * map.c;
    auto corners = cornersOf(destination, map);
    auto errors = ReferenceErrors {};

    for (auto y = 0; y < height; ++y)
    {
        for (auto x = 0; x < width; ++x)
        {
            auto coverage = exactCoverage(corners, x, y);
            auto fromX = x + 0.5 - map.tx;
            auto fromY = y + 0.5 - map.ty;
            auto atX = (map.d * fromX - map.c * fromY) / determinant;
            auto atY = (map.a * fromY - map.b * fromX) / determinant;
            auto column =
                source.x + (atX - destination.x) / destination.width * source.width;
            auto row = source.y
                       + (atY - destination.y) / destination.height * source.height;
            auto texel =
                linearSample(texels,
                             clampedWithin(column, source.x, source.width, 0.5),
                             clampedWithin(row, source.y, source.height, 0.5));
            auto ink = inkOf(texel, image);
            auto& largest = coverage > 1.0 - 1e-9 ? errors.inside : errors.edges;

            for (auto channel = 0; channel < 4; ++channel)
            {
                auto at = 4 * (y * width + x) + channel;
                auto over = 255.0 * ink[channel] + backdrop[at] * (1.0 - ink[3]);
                auto expected = std::lerp((double) backdrop[at], over, coverage);
                largest = std::max(largest, std::abs(drawn[at] - expected));
            }
        }
    }

    return errors;
}

struct NamedMap
{
    std::string name;
    Transform transform;
};

constexpr auto mappedRect = Rect {-20, -15, 40, 30};

Vector<NamedMap> makeMaps()
{
    constexpr auto centre = Point {74.3, 58.6};

    return {
        {"turned", turned(30, {2, 0, 0, 2, 0, 0}, centre)},
        {"turned back and enlarged", turned(-71, {2.6, 0, 0, 2.6, 0, 0}, centre)},
        {"turned slightly", turned(0.7, {2.1, 0, 0, 2.1, 0, 0}, centre)},
        {"sheared", {2, 0, 0.8, 1.9, centre.x, centre.y}},
        {"sheared down", {1.7, 0.6, 0, 2, centre.x, centre.y}},
        {"unevenly scaled", turned(24, {3, 0, 0, 1.1, 0, 0}, centre)},
        {"mirrored", turned(40, {-1.8, 0, 0, 1.8, 0, 0}, centre)},
        {"past the canvas", turned(12, {6, 0, 0, 5, 0, 0}, centre)}};
}

// How far a fill's coverage may be from the exact area, in 255ths: it steps an edge with
// a slope cut to 1/4096, so by up to that much more each pixel along, and rounds down.
double coverageLimit(const Array<Point, 4>& corners)
{
    auto longest = 0.0;

    for (auto i = 0; i < corners.size(); ++i)
    {
        auto from = corners[i];
        auto to = corners[(i + 1) % corners.size()];
        longest =
            std::max({longest, std::abs(to.x - from.x), std::abs(to.y - from.y)});
    }

    return 1.0 + std::min(longest, (double) width) * 256.0 / 4096.0;
}

auto tCoverage = nano::test("Canvas/Compute/quick/deviceSampledEdges") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceSampledEdges"))
        return;

    auto white = textureOf(solidTexels(8, {255, 255, 255, 255}));

    for (const auto& [name, transform]: makeMaps())
    {
        auto corners = cornersOf(mappedRect, transform);
        auto filled = ColorCanvas {width, height};
        filled.setFillColor(1, 1, 1);
        filled.fill(outlineOf(corners));
        auto drawn = drawOn(white, placed({0, 0, 8, 8}, mappedRect, transform));
        auto expected = bytesOf(filled.getBitmap());
        auto largest = 0.0;
        auto isAsFilled = true;
        auto right = 0.0;

        for (const auto& corner: corners)
            right = std::max(right, corner.x);

        for (auto y = 0; y < height; ++y)
        {
            for (auto x = 0; x < width; ++x)
            {
                auto at = 4 * (y * width + x) + 3;

                // A fill cut by the canvas's top or bottom can leave a level of 1 in the
                // rest of the row.
                auto held = x < right ? (int) expected[at] : 0;
                isAsFilled = isAsFilled && drawn[at] == held;
                largest = std::max(
                    largest,
                    std::abs(drawn[at] - 255.0 * exactCoverage(corners, x, y)));
            }
        }

        nano::check(isAsFilled, "as a fill, " + name);
        checkWithin(largest, coverageLimit(corners), "exact area, " + name);
    }
};

auto tReference = nano::test("Canvas/Compute/quick/deviceSampledTransforms") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceSampledTransforms"))
        return;

    // Filter weights of 8 bits put each axis off by up to half a level, and the sample,
    // its premultiplied colour and the blend are each rounded to a byte.
    constexpr auto insideLimit = 2.5;
    auto source = Rect {4, 3, 32, 24};
    auto maps = makeMaps();

    for (auto alpha: alphaKinds)
    {
        auto picture = makePicture(48, 36, alpha != TexelAlpha::straight);

        for (const auto& map: maps)
        {
            auto edgeLimit =
                insideLimit + coverageLimit(cornersOf(mappedRect, map.transform));

            for (auto isTinted: {false, true})
            {
                auto image = placed(source, mappedRect, map.transform);
                image.texelAlpha = alpha;

                if (isTinted)
                {
                    image.tint = Array {0.5f, 1.f, 1.6f, 0.7f};
                    image.mix = Array {0.1f, 0.8f, 0.3f, 0.35f};
                }

                auto errors = errorsAgainstReference(picture, image);
                auto what = map.name + ", alpha kind " + std::to_string((int) alpha);
                checkWithin(errors.inside, insideLimit, "inside, " + what);
                checkWithin(errors.edges, edgeLimit, "edges, " + what);
            }
        }
    }
};

// Level n a solid red of 200 - 50n.
GPU::Texture makeRedLevels()
{
    auto levels = Vector<Texels> {};

    for (auto level = 0; level < 4; ++level)
        levels.add(solidTexels(64 >> level, {200 - 50 * level, 0, 0, 255}));

    return textureOf(levels);
}

auto tMipLevels =
    nano::test("Canvas/Compute/quick/deviceSampledTransformLevels") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceSampledTransformLevels"))
        return;

    auto texture = makeRedLevels();

    auto check = [&](const Transform& transform, double level)
    {
        auto bytes =
            drawOn(texture, placed({0, 0, 64, 64}, {-32, -32, 64, 64}, transform));
        auto red = bytes[4 * (60 * width + 80)];
        checkWithin(std::abs(red - (200.0 - 50.0 * level)),
                    1.5,
                    "level " + std::to_string(level));
    };
    auto scaled = [](double across, double down)
    { return turned(33, {across, 0, 0, down, 0, 0}, {80.5, 60.5}); };

    check(scaled(1.5, 1.5), 0);
    check(scaled(1, 1), 0);
    check(scaled(0.5, 0.5), 1);
    check(scaled(1.0 / 3, 1.0 / 3), std::log2(3.0));
    check(scaled(0.05, 0.05), 3);

    auto angle = 33 * std::numbers::pi / 180.0;
    auto uneven = std::hypot(std::sin(angle), 4 * std::cos(angle));
    check(scaled(1, 0.25), std::log2(uneven));

    // One pixel down is (-1.5, 1) of the image, one across (1, 0).
    check({1, 0, 1.5, 1, 80.5, 60.5}, std::log2(std::hypot(1.5, 1.0)));
};

auto tAtlas = nano::test("Canvas/Compute/quick/deviceSampledWithinSource") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceSampledWithinSource"))
        return;

    // Red within texels [16, 32), green around it.
    auto levels = Vector<Texels> {};

    for (auto level = 0; level < 4; ++level)
    {
        auto texels = solidTexels(64 >> level, {0, 255, 0, 255});

        for (auto y = 16 >> level; y < 32 >> level; ++y)
            for (auto x = 16 >> level; x < 32 >> level; ++x)
            {
                texels.at(x, y, 0) = 255;
                texels.at(x, y, 1) = 0;
            }

        levels.add(texels);
    }

    auto atlas = textureOf(levels);

    for (auto alpha: alphaKinds)
    {
        for (auto scale: {5.0, 2.0, 1.0, 0.7, 0.5, 0.3})
        {
            for (auto source: {Rect {16, 16, 16, 16}, Rect {32, 16, -16, 16}})
            {
                auto image =
                    placed(source,
                           {-8, -8, 16, 16},
                           turned(21, {scale, 0, 0, scale, 0, 0}, {80, 60}));
                image.texelAlpha = alpha;
                auto bytes = drawOn(atlas, image);
                auto green = 0;

                for (auto i = 1; i < bytes.size(); i += 4)
                    green = std::max(green, (int) bytes[i]);

                nano::check(inkedCount(bytes) >= 255 * scale * scale);
                checkWithin(green, 0, "scale " + std::to_string(scale));
            }
        }
    }
};

// White texels through the canvas's state against the same outline filled white.
template <typename Prepare>
int differenceFromFill(const Prepare& prepare)
{
    auto white = textureOf(solidTexels(8, {255, 255, 255, 255}));
    constexpr auto destination = Rect {-40, -25, 80, 50};
    auto transform = turned(27, {1, 0, 0.3, 1, 0, 0}, {77.3, 59.4});
    auto outline = outlineOf(cornersOf(destination, transform));
    auto sampled = ComputeColorCanvas {width, height, Backend::device};
    auto filled = ComputeColorCanvas {width, height, Backend::device};

    for (auto* canvas: {&sampled, &filled})
    {
        drawBackdrop(*canvas);
        prepare(*canvas);
        canvas->setFillColor(1, 1, 1);
    }

    nano::check(
        sampled.drawSampled(white, placed({0, 0, 8, 8}, destination, transform)));
    filled.fill(outline);
    return largestDifference(bytesOf(sampled.getBitmap()),
                             bytesOf(filled.getBitmap()));
}

auto tFills = nano::test("Canvas/Compute/quick/deviceSampledAsFills") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceSampledAsFills"))
        return;

    // An image is blended and then cut to the clip, each rounded to a byte; a fill's
    // coverage scales its colour before the blend.
    constexpr auto limit = 1.0;
    auto clipRect = Path {};
    clipRect.addRect({50.4, 35.3, 45.5, 40.2});
    auto clipEllipse = Path {};
    clipEllipse.addEllipse({42.5, 28.25, 70, 58});

    for (auto mode = 0; mode <= (int) BlendMode::plusLighter; ++mode)
    {
        auto inMode = ", mode " + std::to_string(mode);
        auto plain = [&](auto& canvas) { canvas.setBlendMode((BlendMode) mode); };
        auto faded = [&](auto& canvas)
        {
            plain(canvas);
            canvas.setAlpha(0.6);
        };
        auto toRect = [&](auto& canvas)
        {
            plain(canvas);
            canvas.clip(clipRect);
        };
        auto toEllipse = [&](auto& canvas)
        {
            plain(canvas);
            canvas.clip(clipEllipse);
        };

        checkWithin(differenceFromFill(plain), limit, "plain" + inMode);

        if (mode % 6 != 0)
            continue;

        checkWithin(differenceFromFill(faded), limit, "faded" + inMode);
        checkWithin(differenceFromFill(toRect), limit, "a rect clip" + inMode);
        checkWithin(
            differenceFromFill(toEllipse), limit, "an ellipse clip" + inMode);
    }

    for (auto blur: {0.0, 6.0})
    {
        auto shadowed = [&](auto& canvas)
        { canvas.setShadow({9, -7}, blur, 0.1, 0.1, 0.2, 0.8); };
        auto shadowedInClip = [&](auto& canvas)
        {
            canvas.clip(clipEllipse);
            shadowed(canvas);
        };
        auto withBlur = ", blur " + std::to_string(blur);
        checkWithin(differenceFromFill(shadowed), limit, "a shadow" + withBlur);
        checkWithin(differenceFromFill(shadowedInClip),
                    limit,
                    "a clipped shadow" + withBlur);
    }
};

auto tLayers = nano::test("Canvas/Compute/quick/deviceSampledTransformLayers") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceSampledTransformLayers"))
        return;

    auto page = textureOf(makePicture(48, 36, true));
    auto image = placed({0, 0, 48, 36},
                        {-24, -18, 48, 36},
                        turned(34, {1.4, 0, 0, 1.4, 0, 0}, {82.2, 61.7}));
    image.texelAlpha = TexelAlpha::premultiplied;

    auto canvas = ComputeColorCanvas {width, height, Backend::device};
    canvas.beginLayer({30, 10, 100, 100});
    nano::check(canvas.drawSampled(page, image));
    canvas.endLayer();
    nano::check(bytesOf(canvas.getBitmap()) == drawOn(page, image));
};

auto tClipKept = nano::test("Canvas/Compute/quick/deviceSampledKeepsClip") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceSampledKeepsClip"))
        return;

    auto page = textureOf(makePicture(48, 36, true));
    auto ellipse = Path {};
    ellipse.addEllipse({30.5, 20.25, 90, 78});
    auto image =
        placed({0, 0, 48, 36}, {-24, -18, 48, 36}, turned(34, {}, {60, 60}));

    auto drawAround = [&](const Path* clip, bool drawsImage)
    {
        auto canvas = ComputeColorCanvas {width, height, Backend::device};

        if (clip != nullptr)
            canvas.clip(*clip);

        if (drawsImage)
            nano::check(canvas.drawSampled(page, image));

        canvas.setBlendMode(BlendMode::copy);
        canvas.setFillColor(0.2, 0.7, 0.4);
        canvas.fillRect({0, 0, width, height});
        return bytesOf(canvas.getBitmap());
    };

    nano::check(drawAround(nullptr, true) == drawAround(nullptr, false));
    nano::check(inkedCount(drawAround(&ellipse, true))
                == inkedCount(drawAround(&ellipse, false)));

    auto canvas = ComputeColorCanvas {width, height, Backend::device};
    canvas.clip(ellipse);
    nano::check(canvas.drawSampled(page, image));
    auto before = bytesOf(canvas.getBitmap());
    nano::check(canvas.drawSampled(page, placed({0, 0, 48, 36}, {0, 0, 0, 0}, {})));
    nano::check(before == bytesOf(canvas.getBitmap()));
};

auto tCutByClip = nano::test("Canvas/Compute/quick/deviceSampledCutByClip") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceSampledCutByClip"))
        return;

    auto page = textureOf(makePicture(48, 36, true));

    for (const auto& [name, transform]: makeMaps())
    {
        auto image = placed({6, 5, 30, 24}, mappedRect, transform);
        auto expected = drawOn(page, image);

        auto canvas = ComputeColorCanvas {width, height, Backend::device};
        canvas.clip(outlineOf(cornersOf(mappedRect, transform)));
        image.hasSmoothEdges = false;
        nano::check(canvas.drawSampled(page, image));
        nano::check(bytesOf(canvas.getBitmap()) == expected, name);
    }
};

auto tBatches = nano::test("Canvas/Compute/quick/deviceSampledTransformBatch") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceSampledTransformBatch"))
        return;

    auto page = textureOf(makePicture(48, 36, true));

    auto drawMany = [&](const CoverageLimits& limits)
    {
        auto canvas = ComputeColorCanvas {width, height, Backend::device, limits};

        for (auto i = 0; i < 6; ++i)
            nano::check(canvas.drawSampled(
                page,
                placed({0, 0, 48, 36},
                       {-24, -18, 48, 36},
                       turned(17.0 * i + 5, {}, {25.0 + 20 * i, 60}))));

        auto bytes = bytesOf(canvas.getBitmap());
        auto isWhole = limits.submissionFuel == CoverageLimits {}.submissionFuel;
        nano::check(!isWhole || canvas.statistics().submissions == 1);
        nano::check(canvas.statistics().images == 6);
        return bytes;
    };

    constexpr auto small =
        CoverageLimits {.threadFuel = 700, .submissionFuel = 20000};
    nano::check(drawMany({}) == drawMany(small));
};

auto tBadMaps = nano::test("Canvas/Compute/quick/deviceSampledBadTransforms") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceSampledBadTransforms"))
        return;

    auto white = textureOf(solidTexels(8, {255, 255, 255, 255}));
    auto countOf = [&](const Transform& transform)
    {
        return inkedCount(
            drawOn(white, placed({0, 0, 8, 8}, {-30, -20, 60, 40}, transform)));
    };
    auto good = turned(30, {}, {80, 60});
    nano::check(countOf(good) > 2000);

    for (auto bad: {std::numeric_limits<double>::quiet_NaN(),
                    std::numeric_limits<double>::infinity(),
                    -std::numeric_limits<double>::infinity()})
    {
        for (auto field = 0; field < 6; ++field)
        {
            auto spoiled = good;
            auto fields = Array {&spoiled.a,
                                 &spoiled.b,
                                 &spoiled.c,
                                 &spoiled.d,
                                 &spoiled.tx,
                                 &spoiled.ty};
            *fields[field] = bad;
            nano::check(countOf(spoiled) == 0);
        }
    }

    nano::check(countOf({0, 0, 0, 0, 80, 60}) == 0, "to a point");
    nano::check(countOf({1, 2, 2, 4, 80, 60}) == 0, "to a line");
    nano::check(countOf({1, 1, 0, 0, 80, 60}) == 0, "one side gone");
    nano::check(countOf({1e-9, 1e-9, -1e-9, 1e-9, 80, 60}) == 0, "too small");
    nano::check(countOf(turned(30, {}, {1e30, -1e30})) == 0, "far away");
    nano::check(countOf({1e308, 1e308, -1e308, 1e308, 0, 0}) == 0, "overflowing");

    for (auto scale: {1e3, 1e7, 1e12, 1e100, 1e300})
    {
        auto covering = turned(30, {scale, 0, 0, scale, 0, 0}, {80, 60});
        nano::check(countOf(covering) == width * height,
                    "scaled by " + std::to_string(std::log10(scale)));
        countOf({scale, scale, -scale, scale, -scale, scale});
        countOf({scale, 1, 0, 1 / scale, 80, 60});
        countOf({0, scale, -scale, 0, 80, 60});
    }
};
} // namespace CanvasSampledTransformTests
