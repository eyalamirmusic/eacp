#include "Common.h"

using namespace CanvasTesting;

namespace CanvasImageTests
{
using nano::check;

constexpr auto backdrop = Rgba8 {0, 0, 255, 255};
constexpr auto nothing = Rgba8 {};

TestImage imageOf(int width, int height, std::initializer_list<Rgba8> pixels)
{
    auto image = TestImage {width, height};

    for (const auto& pixel: pixels)
        for (auto value: {pixel.r, pixel.g, pixel.b, pixel.a})
            image.bytes.add(value);

    return image;
}

ColorCanvas drawn(const TestImage& image,
                  const Rect& destination,
                  Interpolation quality,
                  int width,
                  int height)
{
    auto canvas = ColorCanvas {width, height};
    canvas.setInterpolation(quality);
    check(canvas.drawImage(image.view(), destination));
    return canvas;
}

Vector<int> redsOf(const ColorCanvas& canvas, int row)
{
    auto reds = Vector<int> {};

    for (auto x = 0; x < canvas.getBitmap().width; ++x)
        reds.add(canvas.getBitmap().at(x, row).r);

    return reds;
}

TestImage grayRow(std::initializer_list<int> levels)
{
    auto image = TestImage {(int) levels.size(), 1};

    for (auto level: levels)
        for (auto value: {level, level, level, 255})
            image.bytes.add((std::uint8_t) value);

    return image;
}

auto tUpright = nano::test("Canvas/Image/firstRowOnTop") = []
{
    auto image = imageOf(
        2,
        2,
        {{255, 0, 0, 255}, {0, 255, 0, 255}, {200, 100, 50, 128}, {9, 9, 9, 0}});
    auto canvas = drawn(image, {1, 1, 2, 2}, Interpolation::standard, 4, 5);
    const auto& bitmap = canvas.getBitmap();
    check(bitmap.at(1, 2) == Rgba8 {255, 0, 0, 255});
    check(bitmap.at(2, 2) == Rgba8 {0, 255, 0, 255});
    check(bitmap.at(1, 3) == Rgba8 {100, 50, 25, 128}, "premultiplied");
    check(bitmap.at(2, 3) == nothing);
    check(bitmap.at(1, 1) == nothing);
    check(bitmap.at(3, 2) == nothing);
};

auto tStride = nano::test("Canvas/Image/rowsHaveAStride") = []
{
    auto image = noiseImage(8, 6, 11, false);
    auto part = ImageView {image.bytes.data() + (8 + 2) * 4, 3, 4, 8 * 4};
    auto canvas = ColorCanvas {3, 4};
    check(canvas.drawImage(part, {0, 0, 3, 4}));

    for (auto row = 0; row < 4; ++row)
        for (auto x = 0; x < 3; ++x)
        {
            const auto* source = part.pixels + row * part.bytesPerRow + x * 4;
            auto level = (std::uint8_t) ((source[0] * source[3] + 127) / 255);
            check(canvas.getBitmap().at(x, row).r == level);
            check(canvas.getBitmap().at(x, row).a == source[3]);
        }
};

auto tNearest = nano::test("Canvas/Image/nearestSamples") = []
{
    auto image = grayRow({10, 20, 30});
    auto reds = [&](double width)
    {
        return redsOf(
            drawn(image, {0, 0, width, 1}, Interpolation::none, (int) width, 1), 0);
    };
    check(reds(6) == Vector<int> {10, 10, 20, 20, 30, 30});
    check(reds(2) == Vector<int> {10, 30}, "two thirds loses its ties");
    check(reds(1) == Vector<int> {20});
};

auto tLow = nano::test("Canvas/Image/lowSharesAreHalvings") = []
{
    auto image = grayRow({0, 160});
    auto enlarged = [&](double width)
    {
        return redsOf(
            drawn(image, {0, 0, width, 1}, Interpolation::low, (int) width, 1), 0);
    };
    check(enlarged(4) == Vector<int> {0, 20, 140, 160});
    check(enlarged(8) == Vector<int> {0, 0, 10, 40, 120, 150, 160, 160});

    auto wide = grayRow({0, 160, 80, 240});
    auto reduced = redsOf(drawn(wide, {0, 0, 2, 1}, Interpolation::low, 2, 1), 0);
    check(reduced == Vector<int> {80, 160});
    check(drawn(wide, {0, 0, 2, 1}, Interpolation::standard, 2, 1).getBitmap().pixels
          == drawn(wide, {0, 0, 2, 1}, Interpolation::low, 2, 1).getBitmap().pixels);
};

enum class Along
{
    x,
    y
};

struct HalvedImage
{
    int width = 0;
    int height = 0;
    Rect destination;
    int canvasWidth = 0;
    int canvasHeight = 0;
    Rect clip = {0, 0, 1000, 1000};
};

// Even samples along the axis are 101 and odd ones 100, so a pixel of an exact half
// is 100 when its tie goes to the later sample and 101 when to the earlier.
int halvedLevel(const HalvedImage& halved, Along axis, int pixel, int pixelAcross)
{
    auto image = TestImage {halved.width, halved.height};

    for (auto row = 0; row < halved.height; ++row)
        for (auto x = 0; x < halved.width; ++x)
        {
            auto level = 101 - (axis == Along::x ? x : row) % 2;

            for (auto value: {level, level, level, 255})
                image.bytes.add((std::uint8_t) value);
        }

    auto canvas = ColorCanvas {halved.canvasWidth, halved.canvasHeight};
    auto box = Path {};
    box.addRect(halved.clip);
    canvas.clip(box);
    canvas.setInterpolation(Interpolation::low);
    check(canvas.drawImage(image.view(), halved.destination));
    const auto& bitmap = canvas.getBitmap();
    return axis == Along::x ? bitmap.at(pixel, pixelAcross).r
                            : bitmap.at(pixelAcross, pixel).r;
}

auto tHalfByOtherAxis = nano::test("Canvas/Image/otherAxisDecidesTiesOfHalves") = []
{
    auto later = HalvedImage {22, 21, {0, 34, 11, 30}, 64, 64};
    auto earlier = HalvedImage {32, 38, {0, 52, 16, 12}, 64, 64};
    auto earlierRows = HalvedImage {5, 16, {10, 56, 36, 8}, 64, 64};

    for (auto pixel = 0; pixel < 8; ++pixel)
    {
        check(halvedLevel(later, Along::x, pixel, 5) == 100);
        check(halvedLevel(earlier, Along::x, pixel, 5) == 101);
        check(halvedLevel(earlierRows, Along::y, pixel, 20) == 101);
    }
};

auto tHalfClipped = nano::test("Canvas/Image/clippedRowsDecideTiesOfHalves") = []
{
    auto fromRow = [](int row)
    {
        auto height = 30.0 - row;
        return HalvedImage {22, 60, {0, 54, 27, 30}, 51, 84, {2, 54, 7, height}};
    };
    check(halvedLevel(fromRow(8), Along::y, 8, 5) == 101);
    check(halvedLevel(fromRow(9), Along::y, 9, 5) == 100);
    check(halvedLevel(fromRow(9), Along::y, 10, 5) == 101);
    check(halvedLevel(fromRow(16), Along::y, 16, 5) == 101);
    check(halvedLevel(fromRow(17), Along::y, 17, 5) == 100);

    auto columns = HalvedImage {60, 22, {0, 24, 30, 27}, 84, 51, {9, 42, 21, 7}};
    check(halvedLevel(columns, Along::x, 9, 5) == 101);
};

auto tHalfBottom = nano::test("Canvas/Image/bottomDecidesTiesOfHalves") = []
{
    auto near = HalvedImage {7, 98, {2, 7, 7, 49}, 16, 56};
    auto far = HalvedImage {7, 98, {2, 100, 7, 49}, 16, 149};

    for (auto pixel = 1; pixel < 49; ++pixel)
    {
        check(halvedLevel(near, Along::y, pixel, 5) == 101);
        check(halvedLevel(far, Along::y, pixel, 5) == 100);
    }
};

auto tFourfold = nano::test("Canvas/Image/fourfoldReductionIsNearest") = []
{
    auto image = grayRow({0, 40, 80, 120, 160, 200, 240, 250});
    check(redsOf(drawn(image, {0, 0, 2, 1}, Interpolation::low, 2, 1), 0)
          == Vector<int> {80, 240});
};

auto tFractions = nano::test("Canvas/Image/partlyCoveredEdges") = []
{
    auto image = grayRow({255, 255, 255});
    auto canvas = drawn(image, {0.5, 0, 3, 1}, Interpolation::none, 5, 1);
    check(redsOf(canvas, 0) == Vector<int> {127, 255, 255, 127, 0});
};

auto tOutside = nano::test("Canvas/Image/nothingOutsideChanges") = []
{
    auto image = imageOf(1, 1, {{9, 9, 9, 0}});

    for (auto mode: {BlendMode::copy,
                     BlendMode::clear,
                     BlendMode::sourceIn,
                     BlendMode::destinationIn,
                     BlendMode::destinationAtop})
    {
        auto canvas = ColorCanvas {4, 4};
        canvas.setFillColor(0.0, 0.0, 1.0);
        canvas.fillRect({0, 0, 4, 4});
        canvas.setBlendMode(mode);
        check(canvas.drawImage(image.view(), {1, 1, 2, 2}));
        auto changed = 0;

        for (const auto& pixel: canvas.getBitmap().pixels)
            changed += pixel == backdrop ? 0 : 1;

        check(changed == 4);
        check(canvas.getBitmap().at(1, 1) == nothing);
    }
};

auto tClipped = nano::test("Canvas/Image/clipsAndLayers") = []
{
    auto image = noiseImage(20, 20, 5, true);
    auto destination = Rect {-3, -2, 31, 27};
    auto whole = drawn(image, destination, Interpolation::low, 24, 24);

    auto clipped = ColorCanvas {24, 24};
    auto box = Path {};
    box.addRect({5, 6, 9, 8});
    clipped.clip(box);
    clipped.beginLayer();
    check(clipped.drawImage(image.view(), destination));
    clipped.endLayer();

    for (auto row = 0; row < 24; ++row)
        for (auto x = 0; x < 24; ++x)
        {
            auto isInside = x >= 5 && x < 14 && row >= 10 && row < 18;
            check(clipped.getBitmap().at(x, row)
                  == (isInside ? whole.getBitmap().at(x, row) : nothing));
        }
};

// noiseImage(width, height, 5, false) onto a canvas of its reduced size.
struct ReducedNoise
{
    int width = 0;
    int height = 0;
    int reducedWidth = 0;
    int reducedHeight = 0;
    Interpolation quality = Interpolation::medium;
    std::initializer_list<std::uint32_t> pixels;
};

void checkReducedNoise(const ReducedNoise& noise)
{
    auto image = noiseImage(noise.width, noise.height, 5, false);
    auto destination =
        Rect {0, 0, (double) noise.reducedWidth, (double) noise.reducedHeight};
    auto canvas = drawn(
        image, destination, noise.quality, noise.reducedWidth, noise.reducedHeight);
    auto pixels = Vector<std::uint32_t> {};

    for (const auto& pixel: canvas.getBitmap().pixels)
        pixels.add((std::uint32_t) pixel.r << 24 | (std::uint32_t) pixel.g << 16
                   | (std::uint32_t) pixel.b << 8 | pixel.a);

    check(pixels == Vector<std::uint32_t> {noise.pixels});
}

auto tMediumBytes = nano::test("Canvas/Image/bytesOfMedium") = []
{
    checkReducedNoise({13,
                       9,
                       4,
                       3,
                       Interpolation::medium,
                       {0x1e382771,
                        0x33464289,
                        0x342c2954,
                        0x482b2774,
                        0x25403a62,
                        0x4a4352a1,
                        0x493f4387,
                        0x37483194,
                        0x36333c6a,
                        0x2b292451,
                        0x2c424578,
                        0x4d394a88}});
    checkReducedNoise({7, 6, 1, 2, Interpolation::medium, {0x343d357b, 0x312b245f}});
};

auto tHighBytes = nano::test("Canvas/Image/bytesOfHigh") = []
{
    checkReducedNoise({13,
                       9,
                       4,
                       3,
                       Interpolation::high,
                       {0x22592190,
                        0x393b3d78,
                        0x432b3767,
                        0x42211960,
                        0x24312b58,
                        0x3e484d92,
                        0x41424282,
                        0x2d402e8d,
                        0x2e2f6194,
                        0x221d1a3f,
                        0x2f3b396e,
                        0x70324496}});
    checkReducedNoise({7, 6, 1, 2, Interpolation::high, {0x373e3576, 0x332b2061}});
};

auto tHighTie = nano::test("Canvas/Image/highCentreBetweenTwoSamples") = []
{
    checkReducedNoise({10,
                       1,
                       9,
                       1,
                       Interpolation::high,
                       {0x339734d0,
                        0x20131831,
                        0x1d42095a,
                        0x4b65179e,
                        0x4f16434f,
                        0x64397a81,
                        0x5f3046bc,
                        0x191c3a54,
                        0x3f152649}});
};

auto tMixedAxes = nano::test("Canvas/Image/oneAxisReducedTheOtherEnlarged") = []
{
    checkReducedNoise(
        {5, 8, 7, 3, Interpolation::high, {0x557d45c1, 0x34363767, 0x281f2e4b,
                                           0x2526105b, 0x436023a6, 0x3c522491,
                                           0x1a0e2032, 0x50442176, 0x293a506c,
                                           0x1c345768, 0x1f271d63, 0x3249498d,
                                           0x30474a89, 0x2132386b, 0x241e2b61,
                                           0x50110d84, 0x5d15078b, 0x574b1d6d,
                                           0x16171143, 0x1318103c, 0x2630103a}});
};

auto tReducedSize = nano::test("Canvas/Image/leastReduction") = []
{
    for (auto quality: {Interpolation::medium, Interpolation::high})
    {
        check(reducedSampleCount(400, 398, quality) == 400);
        check(reducedSampleCount(400, 397, quality) == 397);
        check(reducedSampleCount(400, 396.003, quality) == 396);
        check(reducedSampleCount(400, 396.005, quality) == 397);
        check(reducedSampleCount(400, 0.001, quality) == 1);
        check(reducedSampleCount(1, 0.5, quality) == 1);
    }

    check(reducedSampleCount(400, 200, Interpolation::low) == 400);

    auto image = noiseImage(9, 7, 21, false);
    auto destination = Rect {1.25, 0.5, 20.5, 7};
    auto low = drawn(image, destination, Interpolation::low, 24, 9);

    for (auto quality: {Interpolation::medium, Interpolation::high})
        check(drawn(image, destination, quality, 24, 9).getBitmap().pixels
                  == low.getBitmap().pixels,
              "enlarged as low");
};

auto tReducedClip = nano::test("Canvas/Image/clippedReductionKeepsItsBytes") = []
{
    auto image = noiseImage(90, 80, 5, false);

    for (auto quality: {Interpolation::medium, Interpolation::high})
    {
        auto destination = Rect {-3, -2, 31.5, 27.25};
        auto whole = drawn(image, destination, quality, 24, 24);
        auto clipped = ColorCanvas {24, 24};
        auto box = Path {};
        box.addRect({5, 6, 9, 8});
        clipped.clip(box);
        clipped.setInterpolation(quality);
        check(clipped.drawImage(image.view(), destination));

        for (auto row = 10; row < 18; ++row)
            for (auto x = 5; x < 14; ++x)
                check(clipped.getBitmap().at(x, row)
                      == whole.getBitmap().at(x, row));
    }
};

std::uint64_t hashOfWeights(Interpolation quality)
{
    auto hash = std::uint64_t {14695981039346656037u};

    for (auto samples = 2; samples < 400; samples += samples < 130 ? 1 : 37)
        for (auto reduced = 1; reduced < samples; ++reduced)
        {
            auto reduction = AxisReduction {samples, reduced, quality, {0, reduced}};

            for (auto i = 0; i < reduced; ++i)
            {
                const auto& span = reduction.spanOf(i);
                const auto* weights = reduction.weightsOf(span);
                hash = (hash ^ (std::uint64_t) span.first) * 1099511628211u;

                for (auto tap = 0; tap < span.count; ++tap)
                    hash = (hash ^ (std::uint16_t) weights[tap]) * 1099511628211u;
            }
        }

    return hash;
}

auto tWeights = nano::test("Canvas/Image/weightsAreTheSameEverywhere") = []
{
    check(hashOfWeights(Interpolation::medium) == 11774764556882407359u);
    check(hashOfWeights(Interpolation::high) == 8799866245610904208u);
};

auto tState = nano::test("Canvas/Image/interpolationIsSavedState") = []
{
    auto image = grayRow({0, 160});
    auto canvas = ColorCanvas {4, 1};
    canvas.setInterpolation(Interpolation::none);
    canvas.save();
    canvas.setInterpolation(Interpolation::low);
    canvas.restore();
    check(canvas.drawImage(image.view(), {0, 0, 4, 1}));
    check(redsOf(canvas, 0) == Vector<int> {0, 0, 160, 160});
};

constexpr auto thirtyDegrees =
    Transform {0.8660254037844387, 0.5, -0.5, 0.8660254037844387, 1.75, -0.5};

// noiseImage(width, height, 5, false) under a transform, in 8 by 6 pixels.
struct TransformedNoise
{
    int width = 0;
    int height = 0;
    Interpolation quality = Interpolation::low;
    Rect destination;
    Transform transform;
    std::initializer_list<std::uint32_t> pixels;
};

void checkTransformedNoise(const TransformedNoise& noise)
{
    auto image = noiseImage(noise.width, noise.height, 5, false);
    auto canvas = ColorCanvas {8, 6};
    canvas.setInterpolation(noise.quality);
    check(canvas.drawImage(image.view(), noise.destination, noise.transform));
    auto pixels = Vector<std::uint32_t> {};

    for (const auto& pixel: canvas.getBitmap().pixels)
        pixels.add((std::uint32_t) pixel.r << 24 | (std::uint32_t) pixel.g << 16
                   | (std::uint32_t) pixel.b << 8 | pixel.a);

    check(pixels == Vector<std::uint32_t> {noise.pixels});
}

auto tRotatedNoneBytes = nano::test("Canvas/Image/bytesOfRotatedNone") = []
{
    checkTransformedNoise(
        {5,
         4,
         Interpolation::none,
         {1, 0.25, 6, 4.5},
         thirtyDegrees,
         {0x00000000, 0x03020204, 0x01100112, 0x021d0221, 0x6c8b1fd8, 0x4415244c,
          0x1c090f20, 0x00000000, 0x0e2d0f3e, 0x1d0e1428, 0x28141c38, 0x662d39cc,
          0x0b193c3d, 0x1a3d00ab, 0x232c518f, 0x07080f1b, 0x1645175e, 0x9837759b,
          0x44367072, 0x662d39cc, 0x5c210b75, 0x1a3d00ab, 0x04090e0f, 0x02030506,
          0x0b04080b, 0x6c27536e, 0x88523c99, 0x04060324, 0x0a381273, 0x0d6682a3,
          0x0739495c, 0x00010101, 0x00000000, 0x2e1c1434, 0x1625093a, 0x1581d2e5,
          0x0d50818c, 0x020c0418, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
          0x09100418, 0x070c0312, 0x00000000, 0x00000000, 0x00000000, 0x00000000}});
};

auto tRotatedLowBytes = nano::test("Canvas/Image/bytesOfRotatedLow") = []
{
    checkTransformedNoise(
        {5,
         4,
         Interpolation::low,
         {1, 0.25, 6, 4.5},
         thirtyDegrees,
         {0x00000000, 0x03020204, 0x030f0313, 0x18320845, 0x4f6926a8, 0x3b152346,
          0x1b0b1225, 0x00000000, 0x0e2d0f3e, 0x1e271845, 0x2719243f, 0x4d2b2ba3,
          0x171d3854, 0x2529327a, 0x232c518f, 0x05070c15, 0x1645175e, 0x626854b5,
          0x49367074, 0x582a37a0, 0x4c270b85, 0x184513ae, 0x0a1c2637, 0x02030506,
          0x0a04080b, 0x6a2a4e6e, 0x4b2d2a64, 0x0b181d42, 0x1f351978, 0x0c586592,
          0x062c3846, 0x00010101, 0x00000000, 0x2c1b1332, 0x4e3b2268, 0x1575b9cf,
          0x09384667, 0x020e071a, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
          0x09100418, 0x07141321, 0x00000000, 0x00000000, 0x00000000, 0x00000000}});
};

auto tRotatedMediumBytes = nano::test("Canvas/Image/bytesOfRotatedMedium") = []
{
    checkTransformedNoise(
        {15,
         9,
         Interpolation::medium,
         {1, 0.25, 6, 4.5},
         thirtyDegrees,
         {0x00000000, 0x03050408, 0x281a2037, 0x3022345a, 0x32333262, 0x463a6497,
          0x1e1c213f, 0x00000000, 0x08171124, 0x1630204d, 0x4a393773, 0x382d2266,
          0x333d3e7d, 0x44564c89, 0x372b4b81, 0x0b080f19, 0x0d231a38, 0x2d332e73,
          0x32362c54, 0x2b40295d, 0x28373975, 0x43535583, 0x54455691, 0x21202039,
          0x04030309, 0x39332e7e, 0x3834357d, 0x3e362a71, 0x423c2679, 0x24221133,
          0x2b152637, 0x0908080f, 0x00000000, 0x121c1837, 0x31514591, 0x272a233a,
          0x24201e42, 0x0809040d, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
          0x1b1e1c27, 0x10121018, 0x00000000, 0x00000000, 0x00000000, 0x00000000}});
};

auto tRotatedHighBytes = nano::test("Canvas/Image/bytesOfRotatedHigh") = []
{
    checkTransformedNoise(
        {15,
         9,
         Interpolation::high,
         {1, 0.25, 6, 4.5},
         thirtyDegrees,
         {0x00000000, 0x04050409, 0x25162235, 0x33213159, 0x302f2e64, 0x4f3d6a9d,
          0x181b223c, 0x00000000, 0x0b1d0e2b, 0x1d331e52, 0x46373a70, 0x3a312263,
          0x3240407d, 0x44505290, 0x2e2d598d, 0x0a09121d, 0x102c1541, 0x2b372f81,
          0x2a392f5e, 0x323a2757, 0x2b42407b, 0x53475583, 0x6352489e, 0x312b1644,
          0x0404030a, 0x362e2b7d, 0x3d3e368f, 0x3932296e, 0x3f39286f, 0x29241336,
          0x1c0c1e27, 0x0d0b0511, 0x00000000, 0x0c181630, 0x224a4584, 0x3032273b,
          0x23231a3e, 0x0a0a040e, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
          0x262b2f39, 0x1618181f, 0x00000000, 0x00000000, 0x00000000, 0x00000000}});
};

auto tShearedBytes = nano::test("Canvas/Image/bytesOfSheared") = []
{
    checkTransformedNoise(
        {4,
         5,
         Interpolation::low,
         {-0.5, 0.5, 5, 5},
         {1, 0, 0.75, -1, 0.5, 5.75},
         {0x04172529, 0x04181e2c, 0x03120d21, 0x041c242c, 0x01020303, 0x00010101,
          0x00000000, 0x00000000, 0x081f3038, 0x1a66a1ba, 0x0e402687, 0x1054519c,
          0x10577194, 0x04090a10, 0x01020204, 0x00000000, 0x00000000, 0x200d072b,
          0x4f1f106a, 0x1f38049f, 0x343b56b0, 0x272e3575, 0x0d150522, 0x01010002,
          0x00000000, 0x00000000, 0x060c1e1e, 0x1c18353f, 0x521c305a, 0x7f4e4394,
          0x1d131144, 0x0705051a, 0x00000000, 0x00000000, 0x01030205, 0x09120f1f,
          0x4c27405e, 0x77346886, 0x3f345f6f, 0x5c332fb8, 0x00000000, 0x00000000,
          0x00000000, 0x091d0a28, 0x1f632186, 0x1f1c1739, 0x10150c25, 0x162e0740}});
};

auto tQuarterBytes = nano::test("Canvas/Image/bytesOfAQuarterTurn") = []
{
    checkTransformedNoise(
        {9,
         7,
         Interpolation::low,
         {0, 0, 6, 7},
         {0, 1, -1, 0, 7, 0},
         {0x161b3c4f, 0x0b422b83, 0x091b1f35, 0x1a192d36, 0xb404a0c1, 0x1e30093f,
          0x1d6447cd, 0x00000000, 0x4835697d, 0x17332352, 0x130b4e61, 0x110d0814,
          0x437688a9, 0x5155157c, 0x84242dbf, 0x00000000, 0x8632698a, 0x2a385bb5,
          0x837368b8, 0x2d362458, 0x4c563886, 0x231a2258, 0x045da6aa, 0x00000000,
          0x607b1ebf, 0x54240a7c, 0x3f183f42, 0x543828d6, 0x140c0117, 0x14141523,
          0x446574c9, 0x00000000, 0x0722062b, 0x15100a33, 0x58730780, 0x2c7e1692,
          0x111b1555, 0x5a69257b, 0x513c5869, 0x00000000, 0x328e32c6, 0x4d1d2756,
          0x0e6a87a9, 0x121e4066, 0x831a04c1, 0x07243e51, 0x3f83bccd, 0x00000000}});
};

auto tMirroredBytes = nano::test("Canvas/Image/bytesOfMirroredHalves") = []
{
    checkTransformedNoise(
        {6,
         12,
         Interpolation::low,
         {0, 0, 8, 6},
         {-1, 0, 0, 1, 8, 0},
         {0x4e1e3c5f, 0x49292d59, 0x4c362666, 0x534c208c, 0x0c232039, 0x3720286e,
          0x4433358b, 0x3b6b52a6, 0x505c44a0, 0x1f56678e, 0x16466076, 0x31232947,
          0x4659359e, 0x1e32136f, 0x192e1a6c, 0x364c529a, 0x1f4f2166, 0x363c2158,
          0x312d224d, 0x0c12243b, 0x1a2b2347, 0x1a161c3d, 0x21142455, 0x372440a9,
          0x5a6b318c, 0x32232247, 0x1e0f1e31, 0x11192439, 0x600b6188, 0x522a227d,
          0x523a1c89, 0x664a4ebd, 0x0f495c77, 0x1b374265, 0x2c3d3c73, 0x4f5f45a7,
          0x3b273b62, 0x3f534d72, 0x3a5d5979, 0x26486b79, 0x11382248, 0x37523281,
          0x3d483292, 0x2c162193, 0x304931cc, 0x48646ec6, 0x4d5667ab, 0x47141465}});
};

auto tScaledByTransform = nano::test("Canvas/Image/uprightTransformsScale") = []
{
    auto image = noiseImage(12, 9, 3, false);
    auto direct = drawn(image, {3, 2, 10, 7}, Interpolation::low, 16, 12);
    auto scaled = ColorCanvas {16, 12};
    scaled.setInterpolation(Interpolation::low);
    check(scaled.drawImage(image.view(), {1, 1, 5, 3.5}, {2, 0, 0, 2, 1, 0}));
    check(scaled.getBitmap().pixels == direct.getBitmap().pixels);
};

auto tTurnedInLayer = nano::test("Canvas/Image/clippedRotationKeepsItsBytes") = []
{
    auto image = noiseImage(40, 30, 4, false);
    auto turned = Transform {0.6, 0.8, -0.8, 0.6, 30, 2};
    auto draw = [&](ColorCanvas& canvas)
    {
        canvas.setInterpolation(Interpolation::high);
        check(canvas.drawImage(image.view(), {0, 0, 32, 20}, turned));
    };

    auto whole = ColorCanvas {48, 40};
    draw(whole);

    auto clipped = ColorCanvas {48, 40};
    auto box = Path {};
    box.addRect({12, 8, 20, 16});
    clipped.clip(box);
    clipped.beginLayer();
    draw(clipped);
    clipped.endLayer();

    for (auto row = 0; row < 40; ++row)
        for (auto x = 0; x < 48; ++x)
        {
            auto isInside = x >= 12 && x < 32 && row >= 16 && row < 32;
            check(clipped.getBitmap().at(x, row)
                  == (isInside ? whole.getBitmap().at(x, row) : nothing));
        }
};

auto tRefusedTransforms = nano::test("Canvas/Image/refusedTransforms") = []
{
    auto image = noiseImage(2, 2, 1, true);
    auto infinite = std::numeric_limits<double>::infinity();
    auto canvas = ColorCanvas {4, 4};
    auto draws = [&](const Transform& transform)
    { return canvas.drawImage(image.view(), {0, 0, 4, 4}, transform); };

    check(!draws({0, 0, 0, 0, 0, 0}));
    check(!draws({1, 1, 1, 1, 0, 0}), "onto a line");
    check(!draws({1, infinite, 0, 1, 0, 0}));
    check(!draws({-1, 0, 0, 1, std::nan(""), 0}));

    for (const auto& pixel: canvas.getBitmap().pixels)
        check(pixel == nothing);

    check(draws({-1, 0, 0, 1, 100, 0}), "outside is drawn");
    check(draws({1e9, 1e9, -1e9, 1e9, 0, -2e9}));
    check(draws({1e-9, 1e-9, -1e-9, 1e-9, 2, 2}));

    auto shadowed = ColorCanvas {4, 4};
    shadowed.setShadow({1, 1}, 2, 0, 0, 0);
    auto drawsShadowed = [&](const Transform& transform)
    { return shadowed.drawImage(image.view(), {0, 0, 4, 4}, transform); };

    check(!drawsShadowed({1, 1, 1, 1, 0, 0}), "onto a line under a shadow");
    check(!drawsShadowed({-1, 0, 0, 1, std::nan(""), 0}));

    for (const auto& pixel: shadowed.getBitmap().pixels)
        check(pixel == nothing);

    check(drawsShadowed({-1, 0, 0, 1, 100, 0}), "outside under a shadow");
    check(drawsShadowed({1e9, 1e9, -1e9, 1e9, 0, -2e9}));
    check(drawsShadowed({1e-9, 1e-9, -1e-9, 1e-9, 2, 2}));
};

auto tRefused = nano::test("Canvas/Image/refusals") = []
{
    auto image = noiseImage(2, 2, 1, true);
    auto infinite = std::numeric_limits<double>::infinity();
    auto refuses = [](ColorCanvas& canvas, const ImageView& view, const Rect& rect)
    {
        auto isRefused = !canvas.drawImage(view, rect);
        auto isBlank = std::all_of(canvas.getBitmap().pixels.begin(),
                                   canvas.getBitmap().pixels.end(),
                                   [](Rgba8 pixel) { return pixel == nothing; });
        return isRefused && isBlank;
    };

    auto canvas = ColorCanvas {4, 4};
    check(refuses(canvas, {}, {0, 0, 4, 4}));
    check(refuses(canvas, {image.bytes.data(), 2, 2, 7}, {0, 0, 4, 4}));
    check(refuses(canvas, image.view(), {0, 0, -4, 4}));
    check(refuses(canvas, image.view(), {0, 0, 4, 0}));
    check(refuses(canvas, image.view(), {infinite, 0, 4, 4}));
    check(refuses(canvas, image.view(), {0, 0, 4, std::nan("")}));

    check(canvas.drawImage(image.view(), {40, 40, 4, 4}), "outside is drawn");
    check(canvas.drawImage(image.view(), {-1e9, -1e9, 2e9, 2e9}));
};

struct Recording
{
    Vector<Scene> scenes;
    Records records;
};

const Recording& recordingNamed(const std::string& name)
{
    static auto loaded = std::map<std::string, Recording> {};

    if (loaded.contains(name))
        return loaded[name];

    auto& recording = loaded[name];

    if (auto directory =
            dataDirectory("EACP_CANVAS_HELDOUT_DIR", EACP_CANVAS_HELDOUT_DIR))
        recording = {readScenes(*directory / (name + ".txt")),
                     readRecords(*directory / (name + ".bin"))};

    return recording;
}

// Compares only the pixels whose clip coverage matches the recording's.
void checkGroup(const std::string& test,
                const std::string& name,
                const std::string& root,
                const Expectation& expectation,
                std::int64_t minimumPixels)
{
    const auto& recording = recordingNamed(name);

    if (recording.scenes.empty() || recording.records.empty())
    {
        reportSkipped(test,
                      "no " + name + ".txt and " + name
                          + ".bin; set EACP_CANVAS_HELDOUT_DIR");
        return;
    }

    auto result = compareExactCoverage(recording.scenes,
                                       recording.records,
                                       expectation.group,
                                       root + "/",
                                       root + "cov/");
    checkResult(result, expectation);
    check(result.pixels >= minimumPixels);
}

constexpr auto tiesAndUnknown = "ties between samples, and unknown";
constexpr auto edgeTies = "edges at whole 1/256ths";
constexpr auto thinCoverage = "coverage of images under a pixel, unknown";

// The groups of MakeImageScenes.py's "reductions"; the larger images are exact.
void checkReductions(const std::string& test,
                     const std::string& name,
                     const std::string& root,
                     const Expectation& whole,
                     const Expectation& between)
{
    checkGroup(test, name, root, whole, 9'050'000);
    checkGroup(test, name, root, between, 3'230'000);
    checkGroup(test, name, root, {root + "/large"}, 2'990'000);
}

auto tProbeWhole = nano::test("Canvas/Image/probeWhole") = []
{
    checkGroup("Canvas/Image/probeWhole",
               "i1-probe1",
               "iw",
               {"iw", false, 123, 238, tiesAndUnknown},
               5'150'000);
};

auto tProbeFraction = nano::test("Canvas/Image/probeFraction") = []
{
    checkGroup("Canvas/Image/probeFraction",
               "i1-probe1",
               "if",
               {"if", false, 61, 113, tiesAndUnknown},
               2'570'000);
};

auto tProbeGrid = nano::test("Canvas/Image/probeGrid") = []
{
    checkGroup("Canvas/Image/probeGrid",
               "i1-probe1",
               "ig",
               {"ig", false, 495, 15, edgeTies},
               920'000);
};

auto tProbeThin = nano::test("Canvas/Image/probeThin") = []
{
    checkGroup("Canvas/Image/probeThin",
               "i1-probe1",
               "it",
               {"it", false, 1416, 191, thinCoverage},
               920'000);
};

auto tProbeLarge = nano::test("Canvas/Image/probeLarge") = []
{ checkGroup("Canvas/Image/probeLarge", "i1-probe1", "ib", {"ib"}, 7'550'000); };

auto tProbeRatios = nano::test("Canvas/Image/probeRatios") = []
{
    checkGroup("Canvas/Image/probeRatios",
               "i2-probe1",
               "ir",
               {"ir", false, 4, 152, tiesAndUnknown},
               6'470'000);
};

auto tProbeHalves = nano::test("Canvas/Image/probeHalves") = []
{
    checkGroup("Canvas/Image/probeHalves",
               "i2-probe1",
               "ih",
               {"ih", false, 8445, 59, tiesAndUnknown},
               6'710'000);
};

auto tProbeMedium = nano::test("Canvas/Image/probeMedium") = []
{
    checkReductions("Canvas/Image/probeMedium",
                    "i3-probe1",
                    "im",
                    {"im/whole"},
                    {"im/between", false, 308, 1, edgeTies});
};

auto tProbeHigh = nano::test("Canvas/Image/probeHigh") = []
{
    checkReductions("Canvas/Image/probeHigh",
                    "i3-probe1",
                    "iq",
                    {"iq/whole", false, 9, 1, "unknown"},
                    {"iq/between", false, 413, 4, edgeTies});
};

auto tHeldOutMedium = nano::test("Canvas/Image/heldOutMedium") = []
{
    checkReductions("Canvas/Image/heldOutMedium",
                    "i3-heldout1",
                    "im",
                    {"im/whole", false, 50, 4, "one row, unknown"},
                    {"im/between", false, 295, 1, edgeTies});
};

auto tHeldOutHigh = nano::test("Canvas/Image/heldOutHigh") = []
{
    checkReductions("Canvas/Image/heldOutHigh",
                    "i3-heldout1",
                    "iq",
                    {"iq/whole", false, 3, 1, "unknown"},
                    {"iq/between", false, 373, 1, edgeTies});
};

auto tHeldOutRatios = nano::test("Canvas/Image/heldOutRatios") = []
{
    checkGroup("Canvas/Image/heldOutRatios",
               "i2-heldout1",
               "ir",
               {"ir", false, 39, 1, tiesAndUnknown},
               6'470'000);
};

auto tHeldOutHalves = nano::test("Canvas/Image/heldOutHalves") = []
{
    checkGroup("Canvas/Image/heldOutHalves", "i2-heldout1", "ih", {"ih"}, 6'710'000);
};

auto tHeldOutWhole = nano::test("Canvas/Image/heldOutWhole") = []
{
    checkGroup("Canvas/Image/heldOutWhole",
               "i1-heldout1",
               "iw",
               {"iw", false, 71, 95, tiesAndUnknown},
               5'150'000);
};

auto tHeldOutFraction = nano::test("Canvas/Image/heldOutFraction") = []
{
    checkGroup("Canvas/Image/heldOutFraction",
               "i1-heldout1",
               "if",
               {"if", false, 102, 24, tiesAndUnknown},
               2'570'000);
};

auto tHeldOutGrid = nano::test("Canvas/Image/heldOutGrid") = []
{
    checkGroup("Canvas/Image/heldOutGrid",
               "i1-heldout1",
               "ig",
               {"ig", false, 566, 1, edgeTies},
               920'000);
};

auto tHeldOutThin = nano::test("Canvas/Image/heldOutThin") = []
{
    checkGroup("Canvas/Image/heldOutThin",
               "i1-heldout1",
               "it",
               {"it", false, 1621, 212, thinCoverage},
               920'000);
};

auto tHeldOutLarge = nano::test("Canvas/Image/heldOutLarge") = []
{
    checkGroup("Canvas/Image/heldOutLarge",
               "i1-heldout1",
               "ib",
               {"ib", false, 1, 1, tiesAndUnknown},
               7'500'000);
};

// Where a pixel lies along one side of an image, in shares of that side.
struct AlongSide
{
    AlongSide(double position, double perColumn, double perRow)
        : fromStart(position)
        , fromEnd(1.0 - position)
        , reach((std::abs(perColumn) + std::abs(perRow)) / 2.0)
    {
    }

    bool isOutside() const { return fromStart <= -reach || fromEnd <= -reach; }
    bool isCut() const { return fromStart < reach || fromEnd < reach; }

    double fromStart = 0.0;
    double fromEnd = 0.0;
    double reach = 0.0;
};

// Where a pixel lies in the images of a scene.
constexpr auto outside = std::uint8_t {0};
constexpr auto inside = std::uint8_t {1};
constexpr auto onEdge = std::uint8_t {2};

void markPartsOf(const Rect& rect,
                 const Transform& transform,
                 const Scene& scene,
                 Vector<std::uint8_t>& parts)
{
    auto area = transform.a * transform.d - transform.b * transform.c;
    auto acrossPerColumn = transform.d / area / rect.width;
    auto acrossPerRow = -transform.c / area / rect.width;
    auto upPerColumn = -transform.b / area / rect.height;
    auto upPerRow = transform.a / area / rect.height;
    auto corner = transform.apply({rect.x, rect.y});

    for (auto i = 0; i < parts.size(); ++i)
    {
        auto x = i % scene.width + 0.5 - corner.x;
        auto y = scene.height - i / scene.width - 0.5 - corner.y;
        auto across = AlongSide {
            x * acrossPerColumn + y * acrossPerRow, acrossPerColumn, acrossPerRow};
        auto up = AlongSide {x * upPerColumn + y * upPerRow, upPerColumn, upPerRow};

        if (across.isOutside() || up.isOutside())
            continue;

        auto part = across.isCut() || up.isCut() ? onEdge : inside;
        parts[i] = std::max(parts[i], (std::uint8_t) part);
    }
}

// Where each pixel of a scene lies in its images: on an edge if on any one's.
Vector<std::uint8_t> partsOf(const Scene& scene)
{
    auto parts = Vector<std::uint8_t> {};
    parts.resize(scene.width * scene.height, outside);
    auto transform = Transform {};
    auto saved = Vector<Transform> {};

    for (const auto& words: scene.commands)
    {
        auto number = [&](int i) { return std::strtod(words[i].c_str(), nullptr); };

        if (words[0] == "save" || words[0] == "layer")
            saved.add(transform);
        else if (words[0] == "restore" || words[0] == "endlayer")
        {
            transform = saved.back();
            saved.pop_back();
        }
        else if (words[0] == "ctm")
            transform = transform.after(
                {number(1), number(2), number(3), number(4), number(5), number(6)});
        else if (words[0] == "image")
            markPartsOf({number(1), number(2), number(3), number(4)},
                        transform,
                        scene,
                        parts);
    }

    return parts;
}

// The bounds of one quality. Outside its images a scene has to be exact.
struct TransformBounds
{
    std::string quality;
    std::int64_t interiorPixels = 0;
    int interiorDifference = 0;
    std::int64_t edgePixels = 0;
    int edgeDifference = 0;
    std::string interiorCause = tiesAndUnknown;
    std::string edgeCause = "a level of a ramp, or a side of about a pixel, unknown";
};

void checkTransformed(const std::string& test,
                      const std::string& name,
                      const std::string& kind,
                      std::initializer_list<TransformBounds> bounds)
{
    const auto& recording = recordingNamed(name);

    if (recording.scenes.empty() || recording.records.empty())
    {
        reportSkipped(test,
                      "no " + name + ".txt and " + name
                          + ".bin; set EACP_CANVAS_HELDOUT_DIR");
        return;
    }

    for (const auto& bound: bounds)
    {
        auto group = "ia/" + kind + "/" + bound.quality;

        auto compare = [&](std::uint8_t part, const Expectation& expectation)
        {
            auto keepPart = [&](const Scene& scene, Vector<std::uint8_t>& pixels)
            {
                auto parts = partsOf(scene);

                for (auto i = 0; i < pixels.size(); ++i)
                    if (parts[i] != part)
                        pixels[i] = 0;
            };

            checkResult(compareExactCoverage(recording.scenes,
                                             recording.records,
                                             group,
                                             "ia/",
                                             "iacov/",
                                             keepPart),
                        expectation);
        };

        Console::print("outside, inside, edges:");
        compare(outside, {group});
        compare(inside,
                {group,
                 bound.interiorPixels == 0,
                 bound.interiorPixels,
                 bound.interiorDifference,
                 bound.interiorCause});
        compare(onEdge,
                {group,
                 bound.edgePixels == 0,
                 bound.edgePixels,
                 bound.edgeDifference,
                 bound.edgeCause});
    }
}

void checkShadows(const std::string& test,
                  const Expectation& expectation,
                  std::int64_t minimumPixels)
{
    checkGroup(test, "s3-probe1", "is", expectation, minimumPixels);
}

auto tShadowWhole = nano::test("Canvas/ImageShadow/probeWhole") = []
{ checkShadows("Canvas/ImageShadow/probeWhole", {"is/whole"}, 3'430'000); };

auto tShadowBetween = nano::test("Canvas/ImageShadow/probeBetween") = []
{
    checkShadows("Canvas/ImageShadow/probeBetween",
                 {"is/between", false, 136, 148, "single rows and columns, unknown"},
                 3'430'000);
};

auto tShadowReduced = nano::test("Canvas/ImageShadow/probeReduced") = []
{
    checkShadows("Canvas/ImageShadow/probeReduced",
                 {"is/reduced", false, 509, 6, edgeTies},
                 12'090'000);
};

auto tShadowThin = nano::test("Canvas/ImageShadow/probeThin") = []
{
    checkShadows("Canvas/ImageShadow/probeThin",
                 {"is/thin", false, 1345, 200, thinCoverage},
                 460'000);
};

auto tShadowCovering = nano::test("Canvas/ImageShadow/probeCovering") = []
{
    checkShadows("Canvas/ImageShadow/probeCovering",
                 {"is/covering", false, 4011, 13, "the share of 1/16, unknown"},
                 460'000);
};

constexpr auto drawnEdges = "mostly edges of the image itself";

// The pixels and level that images of one kind may differ in: over the unit square,
// all of the placement in the transform, and over other rectangles.
struct TransformedShadowBounds
{
    std::int64_t unitPixels = 0;
    int unitDifference = 0;
    std::int64_t rectPixels = 0;
    int rectDifference = 0;
    std::string cause;
};

void checkTransformedShadows(const std::string& test,
                             const std::string& name,
                             const std::string& kind,
                             const TransformedShadowBounds& bounds)
{
    auto check = [&](const std::string& group, std::int64_t pixels, int difference)
    {
        auto expectation =
            Expectation {group, pixels == 0, pixels, difference, bounds.cause};
        checkGroup(test, name, "is", expectation, 3'000'000);
    };
    check("is/" + kind + "/unit", bounds.unitPixels, bounds.unitDifference);
    check("is/" + kind + "/rect", bounds.rectPixels, bounds.rectDifference);
}

auto tShadowRotated = nano::test("Canvas/ImageShadow/probeRotated") = []
{
    checkTransformedShadows("Canvas/ImageShadow/probeRotated",
                            "s4-probe1",
                            "rotate",
                            {580, 43, 69, 33, drawnEdges});
};

auto tShadowSheared = nano::test("Canvas/ImageShadow/probeSheared") = []
{
    checkTransformedShadows("Canvas/ImageShadow/probeSheared",
                            "s4-probe1",
                            "shear",
                            {334, 185, 245, 159, drawnEdges});
};

auto tShadowMirrored = nano::test("Canvas/ImageShadow/probeMirrored") = []
{
    checkTransformedShadows("Canvas/ImageShadow/probeMirrored",
                            "s4-probe1",
                            "mirror",
                            {3213, 14, 118, 170, tiesAndUnknown});
};

auto tShadowQuarters = nano::test("Canvas/ImageShadow/probeQuarterTurns") = []
{
    checkTransformedShadows("Canvas/ImageShadow/probeQuarterTurns",
                            "s4-probe1",
                            "quarter",
                            {24, 1, 71, 251, tiesAndUnknown});
};

auto tShadowThinRotated = nano::test("Canvas/ImageShadow/probeThinRotated") = []
{
    checkGroup("Canvas/ImageShadow/probeThinRotated",
               "s4-probe1",
               "is",
               {"is/thinrotate", false, 3624, 205, thinCoverage},
               1'000'000);
};

auto tShadowCoveringTurned =
    nano::test("Canvas/ImageShadow/probeCoveringTurned") = []
{
    checkGroup("Canvas/ImageShadow/probeCoveringTurned",
               "s4-probe1",
               "is",
               {"is/coverturned", false, 2292, 16, "the share of 1/16, unknown"},
               300'000);
};

constexpr auto notLookedInto = "causes not looked into";

auto tHeldOutShadowWhole = nano::test("Canvas/ImageShadow/heldOutWhole") = []
{
    checkGroup("Canvas/ImageShadow/heldOutWhole",
               "s3-heldout1",
               "is",
               {"is/whole", false, 30, 84, notLookedInto},
               3'430'000);
};

auto tHeldOutShadowBetween = nano::test("Canvas/ImageShadow/heldOutBetween") = []
{
    checkGroup("Canvas/ImageShadow/heldOutBetween",
               "s3-heldout1",
               "is",
               {"is/between", false, 103, 183, notLookedInto},
               3'430'000);
};

auto tHeldOutShadowReduced = nano::test("Canvas/ImageShadow/heldOutReduced") = []
{
    checkGroup("Canvas/ImageShadow/heldOutReduced",
               "s3-heldout1",
               "is",
               {"is/reduced", false, 675, 50, notLookedInto},
               12'090'000);
};

auto tHeldOutShadowThin = nano::test("Canvas/ImageShadow/heldOutThin") = []
{
    checkGroup("Canvas/ImageShadow/heldOutThin",
               "s3-heldout1",
               "is",
               {"is/thin", false, 1635, 147, notLookedInto},
               460'000);
};

auto tHeldOutShadowCovering = nano::test("Canvas/ImageShadow/heldOutCovering") = []
{
    checkGroup("Canvas/ImageShadow/heldOutCovering",
               "s3-heldout1",
               "is",
               {"is/covering", false, 12739, 236, notLookedInto},
               460'000);
};

auto tHeldOutShadowRotated = nano::test("Canvas/ImageShadow/heldOutRotated") = []
{
    checkTransformedShadows("Canvas/ImageShadow/heldOutRotated",
                            "s4-heldout1",
                            "rotate",
                            {194, 210, 66, 46, notLookedInto});
};

auto tHeldOutShadowSheared = nano::test("Canvas/ImageShadow/heldOutSheared") = []
{
    checkTransformedShadows("Canvas/ImageShadow/heldOutSheared",
                            "s4-heldout1",
                            "shear",
                            {161, 220, 245, 253, notLookedInto});
};

auto tHeldOutShadowMirrored = nano::test("Canvas/ImageShadow/heldOutMirrored") = []
{
    checkTransformedShadows("Canvas/ImageShadow/heldOutMirrored",
                            "s4-heldout1",
                            "mirror",
                            {86, 97, 9, 1, notLookedInto});
};

auto tHeldOutShadowQuarters =
    nano::test("Canvas/ImageShadow/heldOutQuarterTurns") = []
{
    checkTransformedShadows("Canvas/ImageShadow/heldOutQuarterTurns",
                            "s4-heldout1",
                            "quarter",
                            {52, 85, 184, 255, notLookedInto});
};

auto tHeldOutShadowThinRotated =
    nano::test("Canvas/ImageShadow/heldOutThinRotated") = []
{
    checkGroup("Canvas/ImageShadow/heldOutThinRotated",
               "s4-heldout1",
               "is",
               {"is/thinrotate", false, 6732, 231, notLookedInto},
               1'000'000);
};

auto tHeldOutShadowCoveringTurned =
    nano::test("Canvas/ImageShadow/heldOutCoveringTurned") = []
{
    checkGroup("Canvas/ImageShadow/heldOutCoveringTurned",
               "s4-heldout1",
               "is",
               {"is/coverturned", false, 3562, 5, notLookedInto},
               300'000);
};

// The alpha that noiseImage(width, height, 77, false) casts 9 pixels to the right,
// over the 7 by 6 pixels from (10, 1).
struct ShadowOfNoise
{
    int width = 0;
    int height = 0;
    Rect destination;
    Interpolation quality = Interpolation::low;
    std::initializer_list<int> alphas;
    Transform transform = {};
};

void checkShadowOfNoise(const ShadowOfNoise& noise)
{
    auto image = noiseImage(noise.width, noise.height, 77, false);
    auto canvas = ColorCanvas {18, 8};
    canvas.setShadow({9, 0}, 0, 0, 0, 0);
    canvas.setInterpolation(noise.quality);
    check(canvas.drawImage(image.view(), noise.destination, noise.transform));
    auto alphas = Vector<int> {};

    for (auto row = 1; row < 7; ++row)
        for (auto x = 10; x < 17; ++x)
            alphas.add(canvas.getBitmap().at(x, row).a);

    check(alphas == Vector<int> {noise.alphas});
}

auto tShadowCutBytes = nano::test("Canvas/ImageShadow/bytesBetweenPixels") = []
{
    checkShadowOfNoise(
        {5,
         4,
         {1.3, 1.6, 6.4, 5.3},
         Interpolation::low,
         {83,  80,  50,  107, 94,  183, 149, 115, 137, 119, 183, 143, 204, 158,
          135, 181, 176, 228, 168, 186, 136, 117, 155, 137, 96,  76,  54,  32,
          77,  114, 120, 134, 127, 127, 89,  29,  44,  48,  54,  52,  53,  37}});
};

auto tShadowUncutBytes = nano::test("Canvas/ImageShadow/bytesAtWholePixels") = []
{
    checkShadowOfNoise(
        {7, 5, {1, 1, 6, 6}, Interpolation::low, {126, 56,  115, 203, 201, 175, 0,
                                                  228, 163, 193, 157, 112, 83,  0,
                                                  94,  125, 143, 136, 149, 179, 0,
                                                  54,  104, 143, 109, 172, 220, 0,
                                                  92,  102, 210, 45,  179, 216, 0,
                                                  166, 153, 216, 65,  99,  110, 0}});
};

auto tShadowReducedBytes = nano::test("Canvas/ImageShadow/bytesOfHigh") = []
{
    checkShadowOfNoise(
        {11,
         13,
         {1.3, 1.6, 6.4, 5.3},
         Interpolation::high,
         {72,  77,  112, 168, 169, 175, 99, 99,  132, 132, 141, 164, 186, 65,
          103, 130, 192, 112, 105, 156, 58, 117, 125, 127, 173, 152, 100, 96,
          134, 130, 112, 145, 178, 158, 58, 57,  48,  39,  54,  73,  79,  25}});
};

auto tShadowRotatedBytes = nano::test("Canvas/ImageShadow/bytesOfRotated") = []
{
    checkShadowOfNoise(
        {5,
         4,
         {0, 0, 5.5, 4.5},
         Interpolation::low,
         {0,  0,   0,   10,  65,  16, 0,  10, 17,  70,  87,  220, 93, 0,
          82, 83,  197, 204, 168, 94, 1,  83, 190, 159, 103, 77,  88, 45,
          22, 134, 131, 132, 99,  75, 21, 0,  41,  54,  29,  0,   0,  0},
         {0.9, 0.3, -0.35, 0.8, 2.6, 1.2}});
};

auto tShadowTurnedBytes = nano::test("Canvas/ImageShadow/bytesOfAQuarterTurn") = []
{
    checkShadowOfNoise(
        {6,
         7,
         {0, 0, 6, 6},
         Interpolation::low,
         {192, 143, 163, 168, 37,  172, 0, 233, 164, 106, 144, 225, 185, 0,
          110, 202, 100, 195, 126, 217, 0, 122, 157, 85,  216, 42,  16,  0,
          60,  225, 95,  58,  184, 199, 0, 134, 163, 102, 116, 205, 236, 0},
         {0, 1, -1, 0, 7, 1}});
};

auto tShadowNarrowBytes = nano::test("Canvas/ImageShadow/bytesOfASampleWide") = []
{
    checkShadowOfNoise(
        {1,
         3,
         {0, 0, 6, 6},
         Interpolation::low,
         {132, 132, 132, 132, 132, 132, 0, 121, 121, 121, 121, 121, 121, 0,
          58,  58,  58,  58,  58,  58,  0, 42,  42,  42,  42,  42,  42,  0,
          5,   5,   5,   5,   5,   5,   0, 0,   0,   0,   0,   0,   0,   0},
         {-1, 0, 0, 1, 7, 1}});
};

// 40 samples of this level in a column but for the brighter one in row 24.
TestImage columnWithBrightRow24(const Rgba8& level, const Rgba8& bright)
{
    auto image = TestImage {1, 40};

    for (auto row = 0; row < image.height; ++row)
    {
        const auto& pixel = row == 24 ? bright : level;

        for (auto value: {pixel.r, pixel.g, pixel.b, pixel.a})
            image.bytes.add(value);
    }

    return image;
}

auto tShadowKeepsRow = nano::test("Canvas/ImageShadow/keepsTheRowAboveTheClip") = []
{
    auto image = columnWithBrightRow24({100, 100, 100, 255}, {200, 200, 200, 255});
    auto redsUnder = [&](double shadowAlpha)
    {
        auto canvas = ColorCanvas {4, 4};
        canvas.setShadow({1000, 0}, 0, 0, 0, 0, shadowAlpha);
        check(canvas.drawImage(image.view(), {0, -56, 4, 160}));
        auto reds = Vector<int> {};

        for (auto row = 0; row < 4; ++row)
            reds.add(canvas.getBitmap().at(0, row).r);

        return reds;
    };

    check(redsUnder(0.0) == Vector<int> {100, 100, 100, 100});
    check(redsUnder(0.003) == Vector<int> {100, 100, 100, 100});
    check(redsUnder(0.5) == Vector<int> {125, 106, 100, 100});
    check(redsUnder(1.0) == Vector<int> {125, 106, 100, 100});
};

auto tShadowCropsRow = nano::test("Canvas/ImageShadow/castsWithoutFartherRows") = []
{
    auto image = columnWithBrightRow24({0, 0, 0, 100}, {0, 0, 0, 200});
    auto canvas = ColorCanvas {16, 4};
    canvas.setShadow({8, 0}, 0, 0, 0, 0);
    check(canvas.drawImage(image.view(), {0, -115, 8, 320}));

    for (const auto& pixel: canvas.getBitmap().pixels)
        check(pixel.a == 100);
};

auto tShadowFar = nano::test("Canvas/ImageShadow/farOffsets") = []
{
    auto image = imageOf(1, 1, {backdrop});
    auto far = ColorCanvas {8, 4};
    far.setShadow({20'000, 20'000}, 0, 0, 0, 0);
    check(far.drawImage(image.view(), {-19'998, -19'999, 1, 1}));
    check(far.getBitmap().at(2, 2) == Rgba8 {0, 0, 0, 255});
    check(far.getBitmap().at(3, 2) == nothing);

    auto huge = ColorCanvas {8, 4};
    huge.setShadow({20'000, 20'000}, 0, 0, 0, 0);
    check(huge.drawImage(image.view(), {-1e9, -1e9, 2e9, 2e9}));

    for (const auto& pixel: huge.getBitmap().pixels)
        check(pixel == backdrop);
};

auto tProbeRotated = nano::test("Canvas/Image/probeRotated") = []
{
    checkTransformed("Canvas/Image/probeRotated",
                     "i4-probe1",
                     "rotate",
                     {{"none", 0, 0, 55, 207},
                      {"low", 0, 0, 42, 31},
                      {"medium", 1, 1, 127, 225},
                      {"high", 2, 3, 27, 10}});
};

auto tProbeSheared = nano::test("Canvas/Image/probeSheared") = []
{
    checkTransformed("Canvas/Image/probeSheared",
                     "i4-probe1",
                     "shear",
                     {{"none", 1, 212, 97, 9},
                      {"low", 1, 1, 117, 92},
                      {"medium", 0, 0, 91, 13},
                      {"high", 1, 6, 102, 38}});
};

auto tProbeMirrored = nano::test("Canvas/Image/probeMirrored") = []
{
    checkTransformed("Canvas/Image/probeMirrored",
                     "i4-probe1",
                     "mirror",
                     {{"none", 76, 209, 66, 242},
                      {"low", 592, 189, 54, 174},
                      {"medium", 9, 5, 2, 2},
                      {"high"}});
};

auto tProbeQuarters = nano::test("Canvas/Image/probeQuarterTurns") = []
{
    checkTransformed("Canvas/Image/probeQuarterTurns",
                     "i4-probe1",
                     "quarter",
                     {{"none", 23, 213, 142, 127},
                      {"low", 1227, 12, 15, 108},
                      {"medium"},
                      {"high"}});
};

auto tProbeThinRotated = nano::test("Canvas/Image/probeThinRotated") = []
{
    checkTransformed("Canvas/Image/probeThinRotated",
                     "i4-probe1",
                     "thin",
                     {{"none", 0, 0, 2165, 232},
                      {"low", 0, 0, 1724, 237},
                      {"medium", 0, 0, 1687, 140},
                      {"high", 4, 1, 2206, 161}});
};

auto tHeldOutRotated = nano::test("Canvas/Image/heldOutRotated") = []
{
    checkTransformed("Canvas/Image/heldOutRotated",
                     "i4-heldout2",
                     "rotate",
                     {{"none", 0, 0, 49, 13},
                      {"low", 2, 2, 203, 255},
                      {"medium", 2, 8, 32, 139},
                      {"high", 1, 1, 115, 3}});
};

auto tHeldOutSheared = nano::test("Canvas/Image/heldOutSheared") = []
{
    checkTransformed("Canvas/Image/heldOutSheared",
                     "i4-heldout2",
                     "shear",
                     {{"none", 3, 34, 102, 211},
                      {"low", 3, 3, 27, 243},
                      {"medium", 5, 23, 191, 21},
                      {"high", 55, 30, 29, 3}});
};

auto tHeldOutMirrored = nano::test("Canvas/Image/heldOutMirrored") = []
{
    checkTransformed("Canvas/Image/heldOutMirrored",
                     "i4-heldout2",
                     "mirror",
                     {{"none", 906, 231, 67, 91},
                      {"low", 478, 201, 65, 154},
                      {"medium", 0, 0, 25, 1},
                      {"high", 2850, 10, 103, 7}});
};

auto tHeldOutQuarters = nano::test("Canvas/Image/heldOutQuarterTurns") = []
{
    checkTransformed("Canvas/Image/heldOutQuarterTurns",
                     "i4-heldout2",
                     "quarter",
                     {{"none", 72, 246, 128, 192},
                      {"low", 495, 155, 13, 1},
                      {"medium", 0, 0, 4, 1},
                      {"high", 2752, 14, 26, 6}});
};

auto tHeldOutThinRotated = nano::test("Canvas/Image/heldOutThinRotated") = []
{
    checkTransformed("Canvas/Image/heldOutThinRotated",
                     "i4-heldout2",
                     "thin",
                     {{"none", 0, 0, 2105, 208},
                      {"low", 0, 0, 2310, 242},
                      {"medium", 0, 0, 1280, 113},
                      {"high", 1, 1, 2190, 131}});
};
} // namespace CanvasImageTests
