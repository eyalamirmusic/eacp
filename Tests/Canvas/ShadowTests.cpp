#include "Common.h"

using namespace CanvasTesting;

namespace CanvasShadowTests
{
using nano::check;

constexpr auto size = 16;
constexpr auto everywhere = Rect {0.0, 0.0, size, size};
constexpr auto blue = Rgba8 {0, 0, 255, 255};
constexpr auto red = Rgba8 {255, 0, 0, 255};
constexpr auto nothing = Rgba8 {};

ColorCanvas blueCanvas()
{
    auto canvas = ColorCanvas {size, size};
    canvas.setFillColor(0.0, 0.0, 1.0);
    canvas.fillRect(everywhere);
    canvas.setFillColor(0.0, 0.0, 0.0);
    return canvas;
}

Rgba8 pixelAt(const ColorCanvas& canvas, int x, int y)
{
    const auto& bitmap = canvas.getBitmap();
    return bitmap.at(x, bitmap.height - 1 - y);
}

void setSharpRedShadow(ColorCanvas& canvas, Point offset)
{
    canvas.setShadow(offset, 0.0, 1.0, 0.0, 0.0);
}

void clipTo(ColorCanvas& canvas, const Rect& rect)
{
    auto path = Path {};
    path.addRect(rect);
    canvas.clip(path);
}

auto tKernel = nano::test("Canvas/Shadow/kernel") = []
{
    check(shadowWeights(0) == Vector<int> {16384});
    check(shadowWeights(1) == Vector<int> {12893, 1745});
    check(shadowWeights(2) == Vector<int> {6596, 4000, 892});
    check(shadowWeights(3) == Vector<int> {4434, 3551, 1823, 600});
    check(shadowWeights(5) == Vector<int> {2686, 2479, 1950, 1307, 746, 363});
    check(shadowWeights(16384).empty());
};

auto tRadius = nano::test("Canvas/Shadow/radius") = []
{
    check(shadowRadius(-3.0) == 0);
    check(shadowRadius(0.0) == 0);
    check(shadowRadius(0.499) == 0);
    check(shadowRadius(0.5) == 1);
    check(shadowRadius(1.0) == 1);
    check(shadowRadius(1.0001) == 2);
    check(shadowRadius(20.0) == 20);
    check(shadowRadius(std::nan("")) == 0);
};

auto tOffset = nano::test("Canvas/Shadow/offsetRoundsToWholePixels") = []
{
    auto shifted = [](double right, double up)
    {
        auto shift = shadowShiftOf({.offset = {right, up}});
        return std::pair {shift.right, shift.up};
    };

    check(shifted(4.49, -4.49) == std::pair {4, -4});
    check(shifted(4.5, 0.0) == std::pair {5, 0});
    check(shifted(0.0, -4.5) == std::pair {0, -5});
    check(shifted(-0.4, 0.51) == std::pair {0, 1});
};

auto tShapeBox = nano::test("Canvas/Shadow/shapeBoxGrowsPerAxis") = []
{
    auto shadow = Shadow {.offset = {-3.5, 1.2}, .blur = 2.4};
    check(shadowedShapeBox({0, 0, 10, 20}, shadow) == PixelBox {-7, -4, 17, 24});
};

auto tImpulse = nano::test("Canvas/Shadow/blurOfOnePixel") = []
{
    constexpr int expected[5][5] = {{1, 3, 6, 3, 1},
                                    {3, 15, 25, 15, 3},
                                    {6, 25, 41, 25, 6},
                                    {3, 15, 25, 15, 3},
                                    {1, 3, 6, 3, 1}};
    auto canvas = ColorCanvas {size, size};
    canvas.setFillColor(0.0, 0.0, 0.0);
    canvas.setShadow({6.0, -5.0}, 2.0, 0.0, 0.0, 0.0);
    canvas.fillRect({3.0, 12.0, 1.0, 1.0});

    for (auto y = 0; y < size; ++y)
        for (auto x = 0; x < size; ++x)
        {
            auto column = x - 7;
            auto row = y - 5;
            auto isLit = column >= 0 && column < 5 && row >= 0 && row < 5;
            auto wanted = isLit ? expected[row][column] : 0;

            if (x == 3 && y == 12)
                wanted = 255;

            check((int) pixelAt(canvas, x, y).a == wanted);
        }
};

auto tOutside = nano::test("Canvas/Shadow/castFromOutsideBitmapAndClip") = []
{
    auto near = blueCanvas();
    clipTo(near, {8.0, 0.0, 8.0, size});
    setSharpRedShadow(near, {20.0, -30.0});
    near.fillRect({-14.0, 34.0, 6.0, 3.0});
    check(pixelAt(near, 7, 5) == blue, "the clip cuts the shadow");
    check(pixelAt(near, 8, 5) == red);
    check(pixelAt(near, 11, 6) == red);
    check(pixelAt(near, 12, 5) == blue);
    check(pixelAt(near, 8, 7) == blue);

    auto far = blueCanvas();
    setSharpRedShadow(far, {20'000.0, -20'000.0});
    auto path = Path {};
    path.addRect({-19'996.0, 20'002.0, 3.0, 4.0});
    far.fill(path);
    check(pixelAt(far, 4, 2) == red);
    check(pixelAt(far, 6, 5) == red);
    check(pixelAt(far, 3, 2) == blue);
    check(pixelAt(far, 7, 6) == blue);
};

auto tNegativeRect = nano::test("Canvas/Shadow/fillRectLeftOfTheOrigin") = []
{
    auto canvas = ColorCanvas {size, size};
    setSharpRedShadow(canvas, {20.0, 0.0});
    canvas.fillRect({-18.0, 0.0, 6.0, size});
    check(pixelAt(canvas, 1, 4) == nothing);
    check(pixelAt(canvas, 2, 4) == Rgba8 {254, 0, 0, 254});
    check(pixelAt(canvas, 3, 4) == red);
    check(pixelAt(canvas, 7, 4) == red);
    check(pixelAt(canvas, 8, 4) == nothing);
};

auto tFaint = nano::test("Canvas/Shadow/faintShadowIsLeftOut") = []
{
    auto shadowed = [](double shadowAlpha, double fillAlpha, double alpha)
    {
        auto canvas = blueCanvas();
        canvas.setBlendMode(BlendMode::copy);
        canvas.setShadow({8.0, 0.0}, 0.0, 1.0, 0.0, 0.0, shadowAlpha);
        canvas.setFillColor(0.0, 0.0, 0.0, fillAlpha);
        canvas.setAlpha(alpha);
        canvas.fillRect({0.0, 0.0, 4.0, 4.0});
        return pixelAt(canvas, 9, 1);
    };

    check(shadowed(0.0039, 1.0, 1.0) == blue);
    check(shadowed(0.004, 1.0, 1.0) == Rgba8 {1, 0, 0, 1});
    check(shadowed(0.1, 0.1, 0.3) == blue);
    check(shadowed(0.5, 0.5, 0.5) == Rgba8 {32, 0, 0, 32});
};

auto tUnder = nano::test("Canvas/Shadow/liesUnderTheShape") = []
{
    auto canvas = ColorCanvas {size, size};
    setSharpRedShadow(canvas, {4.0, 0.0});
    canvas.setFillColor(0.0, 0.0, 1.0, 0.5);
    canvas.fillRect({0.0, 0.0, 8.0, size});
    check(pixelAt(canvas, 1, 1) == Rgba8 {0, 0, 128, 128});
    check(pixelAt(canvas, 5, 1) == Rgba8 {64, 0, 128, 192});
    check(pixelAt(canvas, 9, 1) == Rgba8 {128, 0, 0, 128});
};

auto tClear = nano::test("Canvas/Shadow/clearingFillsCastAtAnyAlpha") = []
{
    auto canvas = blueCanvas();
    canvas.setBlendMode(BlendMode::clear);
    canvas.setFillColor(0.0, 0.0, 0.0, 0.001);
    setSharpRedShadow(canvas, {8.0, 0.0});
    canvas.fillRect({0.0, 0.0, 4.0, 4.0});
    check(pixelAt(canvas, 1, 1) == nothing);
    check(pixelAt(canvas, 9, 1) == nothing);
    check(pixelAt(canvas, 13, 1) == blue);

    auto line = Path {};
    line.moveTo({0.0, 10.0});
    line.lineTo({4.0, 10.0});
    canvas.stroke(line, {.width = 4.0});
    check(pixelAt(canvas, 1, 10) == nothing);
    check(pixelAt(canvas, 9, 10) == nothing);
    check(pixelAt(canvas, 13, 10) == blue);
};

auto tState = nano::test("Canvas/Shadow/state") = []
{
    auto canvas = blueCanvas();
    check(!canvas.hasShadow());
    canvas.save();
    setSharpRedShadow(canvas, {8.0, 0.0});
    canvas.save();
    canvas.clearShadow();
    canvas.fillRect({0.0, 0.0, 2.0, 2.0});
    check(pixelAt(canvas, 8, 1) == blue);
    canvas.restore();
    check(canvas.hasShadow());
    canvas.fillRect({0.0, 4.0, 2.0, 2.0});
    check(pixelAt(canvas, 8, 5) == red);
    canvas.restore();
    check(!canvas.hasShadow());

    canvas.beginLayer();
    setSharpRedShadow(canvas, {8.0, 0.0});
    canvas.fillRect({0.0, 8.0, 2.0, 2.0});
    canvas.endLayer();
    check(!canvas.hasShadow());
    check(pixelAt(canvas, 8, 9) == red, "a shadow set inside a layer casts there");
};

auto tLayer = nano::test("Canvas/Shadow/layerCastsAsOneImage") = []
{
    auto canvas = ColorCanvas {size, size};
    setSharpRedShadow(canvas, {0.0, 8.0});
    canvas.setAlpha(0.5);
    canvas.beginLayer();
    check(!canvas.hasShadow());
    canvas.setFillColor(0.0, 0.0, 1.0);
    canvas.fillRect({0.0, 0.0, 6.0, 4.0});
    canvas.setFillColor(0.0, 1.0, 0.0);
    canvas.fillRect({4.0, 0.0, 4.0, 4.0});
    canvas.endLayer();
    check(canvas.hasShadow());
    check(pixelAt(canvas, 1, 1) == Rgba8 {0, 0, 128, 128});
    check(pixelAt(canvas, 5, 1) == Rgba8 {0, 128, 0, 128});
    check(pixelAt(canvas, 1, 9) == Rgba8 {128, 0, 0, 128});
    check(pixelAt(canvas, 5, 9) == Rgba8 {128, 0, 0, 128});
    check(pixelAt(canvas, 8, 9) == nothing);
};

auto tLayerOutside = nano::test("Canvas/Shadow/layerCastsFromOutsideTheBitmap") = []
{
    auto canvas = blueCanvas();
    clipTo(canvas, {8.0, 0.0, 8.0, size});
    setSharpRedShadow(canvas, {20.0, -30.0});
    canvas.beginLayer();
    canvas.save();
    clipTo(canvas, {-14.0, 34.0, 5.0, 8.0});
    canvas.fillRect({-14.0, 34.0, 6.0, 3.0});
    canvas.restore();
    auto path = Path {};
    path.addRect({-6.0, 34.0, 1.0, 1.0});
    canvas.fill(path);
    canvas.endLayer();
    check(pixelAt(canvas, 7, 5) == blue, "the clip cuts the shadow");
    check(pixelAt(canvas, 8, 5) == red);
    check(pixelAt(canvas, 10, 6) == red);
    check(pixelAt(canvas, 11, 6) == blue, "the clip in the layer cuts the caster");
    check(pixelAt(canvas, 14, 4) == red);
    check(pixelAt(canvas, 15, 4) == blue);
};

auto tLayerRect = nano::test("Canvas/Shadow/layerRectGrowsByTheShadowsReach") = []
{
    auto drawn = [](bool hasShadow)
    {
        auto canvas = ColorCanvas {size, size};

        if (hasShadow)
            setSharpRedShadow(canvas, {2.0, 0.0});

        canvas.beginLayer({6.0, 6.0, 2.0, 2.0});
        canvas.setFillColor(0.0, 0.0, 1.0);
        canvas.fillRect(everywhere);
        canvas.endLayer();
        return canvas;
    };

    check(pixelAt(drawn(false), 5, 6) == nothing);
    check(pixelAt(drawn(false), 6, 6) == blue);
    check(pixelAt(drawn(true), 2, 6) == nothing);
    check(pixelAt(drawn(true), 3, 6) == blue);
    check(pixelAt(drawn(true), 10, 5) == blue);
    check(pixelAt(drawn(true), 10, 4) == nothing);
    check(pixelAt(drawn(true), 11, 6) == red, "the shadow leaves the rect");
    check(pixelAt(drawn(true), 13, 6) == nothing);
};

auto tFaintLayer = nano::test("Canvas/Shadow/faintShadowLeavesTheLayerRect") = []
{
    auto canvas = ColorCanvas {size, size};
    canvas.setShadow({2.0, 0.0}, 0.0, 1.0, 0.0, 0.0, 0.0039);
    canvas.beginLayer({6.0, 6.0, 2.0, 2.0});
    canvas.setFillColor(0.0, 0.0, 1.0);
    canvas.fillRect(everywhere);
    canvas.endLayer();
    check(pixelAt(canvas, 6, 6) == blue);
    check(pixelAt(canvas, 5, 6) == nothing);
    check(pixelAt(canvas, 8, 6) == nothing);
};

auto tFarLayer = nano::test("Canvas/Shadow/layerWithADistantShadowStillLands") = []
{
    auto canvas = ColorCanvas {size, size};
    setSharpRedShadow(canvas, {200'000.0, -200'000.0});
    canvas.beginLayer();
    canvas.setFillColor(0.0, 0.0, 1.0);
    canvas.fillRect({2.0, 2.0, 4.0, 4.0});
    canvas.endLayer();
    check(pixelAt(canvas, 3, 3) == blue);
    check(pixelAt(canvas, 8, 8) == nothing);
};

auto tUnbalanced = nano::test("Canvas/Shadow/unbalancedStateAroundALayer") = []
{
    auto canvas = ColorCanvas {size, size};
    canvas.save();
    clipTo(canvas, {4.0, 4.0, 8.0, 8.0});
    setSharpRedShadow(canvas, {-4.0, 0.0});
    canvas.beginLayer();
    canvas.setFillColor(0.0, 0.0, 1.0);
    canvas.restore();
    check(canvas.hasShadow());
    canvas.clearShadow();
    canvas.setFillColor(0.0, 0.0, 1.0);
    canvas.fillRect(everywhere);
    canvas.endLayer();
    check(!canvas.hasShadow(), "the restore inside took the state with the shadow");
    check(pixelAt(canvas, 5, 5) == blue);
    check(pixelAt(canvas, 1, 5) == nothing, "the clip in the layer holds");
    check(pixelAt(canvas, 13, 5) == nothing);
};

struct RecordedPixel
{
    int x = 0;
    int y = 0;
    Rgba8 value;
};

void checkPixels(const ColorCanvas& canvas, const Vector<RecordedPixel>& expected)
{
    for (const auto& pixel: expected)
        check(pixelAt(canvas, pixel.x, pixel.y) == pixel.value);
}

auto tLinear = nano::test("Canvas/Shadow/bytesOfALinearGradient") = []
{
    auto canvas = blueCanvas();
    clipTo(canvas, {6.0, 0.0, 10.0, size});
    canvas.setShadow({3.0, -2.0}, 2.0, 1.0, 0.0, 0.0, 0.8);
    canvas.drawLinearGradient({{0.0, 0.0, 1.0, 0.0, 1.0}, {1.0, 0.0, 1.0, 0.0, 0.2}},
                              {2.0, 0.0},
                              {14.0, 0.0},
                              {true, false});
    checkPixels(canvas,
                {{6, 8, {58, 175, 22, 255}},
                 {8, 8, {66, 145, 44, 255}},
                 {9, 3, {68, 131, 56, 255}},
                 {11, 7, {77, 87, 91, 255}},
                 {13, 12, {65, 59, 131, 255}},
                 {15, 15, {3, 0, 252, 255}},
                 {7, 12, {60, 161, 34, 255}},
                 {4, 7, blue},
                 {12, 6, {74, 73, 108, 255}},
                 {10, 1, {70, 116, 69, 255}}});
};

auto tRadial = nano::test("Canvas/Shadow/bytesOfARadialGradient") = []
{
    auto canvas = blueCanvas();
    clipTo(canvas, {5.0, 0.0, 11.0, size});
    canvas.setShadow({3.0, -2.0}, 2.0, 1.0, 0.0, 0.0, 0.8);
    canvas.drawRadialGradient({{0.0, 0.0, 1.0, 0.0, 0.9}, {1.0, 0.0, 1.0, 0.0, 0.3}},
                              {10.0, 9.0},
                              0.0,
                              {10.0, 9.0},
                              6.0,
                              {false, false});
    checkPixels(canvas,
                {{6, 8, {8, 137, 110, 255}},
                 {8, 8, {19, 191, 45, 255}},
                 {9, 3, {45, 92, 118, 255}},
                 {11, 7, {43, 180, 32, 255}},
                 {13, 12, {32, 104, 119, 255}},
                 {15, 15, blue},
                 {7, 12, {1, 115, 139, 255}},
                 {4, 7, blue},
                 {12, 6, {74, 136, 45, 255}},
                 {10, 1, {30, 0, 225, 255}}});
};

auto tLayerBytes = nano::test("Canvas/Shadow/bytesOfALayerOnAnOpaqueBitmap") = []
{
    auto canvas = ColorCanvas {size, size, BitmapAlpha::ignored};
    canvas.setFillColor(0.0, 0.0, 1.0, 0.6);
    canvas.fillRect(everywhere);
    clipTo(canvas, {4.0, 0.0, 8.0, size});
    canvas.setShadow({20.0, 1.0}, 2.0, 1.0, 0.0, 0.0, 0.8);
    canvas.setAlpha(0.7);
    canvas.setBlendMode(BlendMode::sourceAtop);
    canvas.beginLayer();
    canvas.setFillColor(0.0, 1.0, 0.0, 0.5);
    canvas.fillRect({-16.0, 4.0, 6.0, 6.0});
    canvas.fillRect({5.0, 5.0, 3.0, 9.0});
    canvas.endLayer();
    checkPixels(canvas,
                {{6, 8, {47, 90, 71, 208}},
                 {8, 8, {68, 0, 112, 180}},
                 {9, 3, {3, 0, 151, 154}},
                 {11, 7, {4, 0, 151, 155}},
                 {13, 12, {0, 0, 153, 153}},
                 {7, 12, {3, 90, 98, 190}},
                 {4, 7, {50, 0, 123, 173}}});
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

Shadow shadowOf(const Scene& scene)
{
    for (const auto& words: scene.commands)
        if (words[0] == "shadow")
            return {.offset = {std::strtod(words[1].c_str(), nullptr),
                               std::strtod(words[2].c_str(), nullptr)},
                    .blur = std::strtod(words[3].c_str(), nullptr)};

    return {};
}

// The pixels, by row from the top, that a coverage scene's differing pixels can
// change.
class ExactPixels
{
public:
    explicit ExactPixels(const Scene& sceneToUse)
        : scene(sceneToUse)
    {
        pixels.resize(scene.width * scene.height, 1);
    }

    // The pixels of a coverage scene whose lower left one is at (left, bottom).
    template <typename Exclude>
    bool compare(const Scene& coverage,
                 const Records& records,
                 int left,
                 int bottom,
                 Exclude&& exclude)
    {
        auto record = records.find(coverage.name);
        auto mask = colorCoverage(coverage, records);

        if (record == records.end() || !mask
            || (int) record->second.bytes.size() != mask->pixels.size())
            return false;

        for (auto y = 0; y < mask->height; ++y)
            for (auto x = 0; x < mask->width; ++x)
            {
                auto i = (mask->height - 1 - y) * mask->width + x;

                if (mask->pixels[i] != (std::uint8_t) record->second.bytes[i])
                    exclude(left + x, bottom + y);
            }

        return true;
    }

    void exclude(int x, int y)
    {
        if (x >= 0 && x < scene.width && y >= 0 && y < scene.height)
            pixels[(scene.height - 1 - y) * scene.width + x] = 0;
    }

    void excludeAround(int x, int y, int radius)
    {
        for (auto row = y - radius; row <= y + radius; ++row)
            for (auto column = x - radius; column <= x + radius; ++column)
                exclude(column, row);
    }

    bool contains(int i) const { return pixels[i] != 0; }

private:
    const Scene& scene;
    Vector<std::uint8_t> pixels;
};

using ScenesByName = std::map<std::string, const Scene*>;

std::optional<ExactPixels> exactPixels(const Scene& scene,
                                       const ScenesByName& byName,
                                       const Records& records,
                                       const std::string& coverageName)
{
    auto exact = ExactPixels {scene};
    auto shadow = shadowOf(scene);
    auto shift = shadowShiftOf(shadow);
    auto radius = shadowRadius(shadow.blur);

    auto clip = byName.find(coverageName + "/clip");
    auto shapePrefix = coverageName + "/shape/";

    auto excludeClip = [&](int x, int y) { exact.exclude(x, y); };
    auto excludeShape = [&](int x, int y)
    {
        exact.exclude(x, y);
        exact.excludeAround(x + shift.right, y + shift.up, radius);
    };

    if (clip == byName.end()
        || !exact.compare(*clip->second, records, 0, 0, excludeClip))
        return std::nullopt;

    for (auto shape = byName.lower_bound(shapePrefix);
         shape != byName.end() && shape->first.starts_with(shapePrefix);
         ++shape)
    {
        auto corner = Strings::split(
            std::string_view {shape->first}.substr(shapePrefix.size()), '/');
        auto left = std::atoi(std::string {corner[0]}.c_str());
        auto bottom = std::atoi(std::string {corner[1]}.c_str());

        if (!exact.compare(*shape->second, records, left, bottom, excludeShape))
            return std::nullopt;
    }

    return exact;
}

struct ShadowResult
{
    GroupResult exact;
    int excludedPixels = 0;
    int excludedThatDiffer = 0;
};

ShadowResult compareShadows(const Recording& recording,
                            const ScenesByName& byName,
                            const std::string& root,
                            int mode)
{
    auto result = ShadowResult {};
    auto& exact = result.exact;
    auto group = root + "/" + std::to_string(mode);

    for (const auto& scene: recording.scenes)
    {
        if (!isInGroup(scene.name, group))
            continue;

        auto coverageName = root + "cov" + scene.name.substr(root.size());
        auto pixels = exactPixels(scene, byName, recording.records, coverageName);
        auto found = recording.records.find(scene.name);

        if (!pixels || found == recording.records.end())
        {
            ++exact.missing;
            continue;
        }

        auto bitmap = replayColor(scene, recording.records);

        if (!bitmap)
        {
            ++exact.unsupported;
            continue;
        }

        auto bytes = bytesOf(*bitmap);
        auto differing = 0;

        for (auto i = 0; i < scene.width * scene.height; ++i)
        {
            auto worst = 0;

            for (auto c = i * 4; c < i * 4 + 4; ++c)
                worst = std::max(
                    worst,
                    std::abs((int) bytes[c]
                             - (int) (std::uint8_t) found->second.bytes[c]));

            if (!pixels->contains(i))
            {
                ++result.excludedPixels;
                result.excludedThatDiffer += worst != 0 ? 1 : 0;
                continue;
            }

            ++exact.pixels;
            differing += worst != 0 ? 1 : 0;
            exact.worstDifference = std::max(exact.worstDifference, worst);
        }

        ++exact.images;
        exact.exactImages += differing == 0 ? 1 : 0;
        exact.differingPixels += differing;

        if (differing > 0)
            Console::print(
                Strings::format("{}: {} pixels differ where coverage matches",
                                scene.name,
                                differing));
    }

    return result;
}

struct ShadowBounds
{
    int differing = 0;
    int worst = 0;
    int excludedPixels = 0;
    int excludedThatDiffer = 0;
    int differingInState = 0;
    int worstInState = 0;
};

void checkEveryMode(const Recording& recording,
                    const std::string& root,
                    const ShadowBounds& bounds)
{
    auto byName = ScenesByName {};

    for (const auto& scene: recording.scenes)
        byName[scene.name] = &scene;

    auto total = ShadowResult {};
    auto& exact = total.exact;

    for (auto mode = 0; mode < 28; ++mode)
    {
        auto result = compareShadows(recording, byName, root, mode);
        const auto& part = result.exact;
        Console::print(describe(root + "/" + std::to_string(mode), part));
        check(part.images > 0);
        exact.images += part.images;
        exact.exactImages += part.exactImages;
        exact.missing += part.missing;
        exact.unsupported += part.unsupported;
        exact.pixels += part.pixels;
        exact.differingPixels += part.differingPixels;
        exact.worstDifference =
            std::max(exact.worstDifference, part.worstDifference);
        total.excludedPixels += result.excludedPixels;
        total.excludedThatDiffer += result.excludedThatDiffer;
    }

    Console::print(Strings::format("{} pixels left out, {} of them differ",
                                   total.excludedPixels,
                                   total.excludedThatDiffer));
    checkResult(exact,
                {root,
                 false,
                 bounds.differing,
                 bounds.worst,
                 "pixels whose coverage matches"});
    check(total.excludedPixels <= bounds.excludedPixels);
    check(total.excludedThatDiffer <= bounds.excludedThatDiffer);
}

void checkShadows(const std::string& test,
                  const std::string& name,
                  const std::string& root,
                  const ShadowBounds& bounds)
{
    auto recording = loadRecording(test, name);

    if (!recording)
        return;

    checkEveryMode(*recording, root, bounds);
    checkExpectation(recording->scenes,
                     recording->records,
                     {root + "state",
                      false,
                      bounds.differingInState,
                      bounds.worstInState,
                      "cause not isolated"});
}

struct ImageBounds
{
    ShadowBounds layers;
    ShadowBounds gradients;
    int differingNested = 0;
    int worstNested = 0;
    int differingNestedGradients = 0;
    int worstNestedGradients = 0;
};

void checkImages(const std::string& test,
                 const std::string& name,
                 const std::string& root,
                 const ImageBounds& bounds)
{
    auto recording = loadRecording(test, name);

    if (!recording)
        return;

    auto checkNested =
        [&](const std::string& group, int differing, int worst, const char* why)
    {
        checkExpectation(recording->scenes,
                         recording->records,
                         {root + group, false, differing, worst, why});
    };

    checkEveryMode(*recording, root + "layer", bounds.layers);
    checkEveryMode(*recording, root + "gradient", bounds.gradients);
    checkNested("nested",
                bounds.differingNested,
                bounds.worstNested,
                "mostly fills' shadows");
    checkNested("nestedgradient",
                bounds.differingNestedGradients,
                bounds.worstNestedGradients,
                "mostly fills' shadows and gradients' own pixels");
}

auto tImageProbe = nano::test("Canvas/Shadow/imageProbe") = []
{
    checkImages("Canvas/Shadow/imageProbe",
                "s2-probe1",
                "ip",
                {.layers = {.differing = 14,
                            .worst = 1,
                            .excludedPixels = 243515,
                            .excludedThatDiffer = 2771},
                 .gradients = {.differing = 58,
                               .worst = 219,
                               .excludedPixels = 261,
                               .excludedThatDiffer = 72},
                 .differingNested = 249,
                 .worstNested = 72,
                 .differingNestedGradients = 612,
                 .worstNestedGradients = 164});
};

auto tImageHeldOut = nano::test("Canvas/Shadow/imageHeldOut") = []
{
    checkImages("Canvas/Shadow/imageHeldOut",
                "s2-heldout1",
                "ih",
                {.layers = {.differing = 15,
                            .worst = 1,
                            .excludedPixels = 263050,
                            .excludedThatDiffer = 2152},
                 .gradients = {.differing = 223,
                               .worst = 54,
                               .excludedPixels = 234,
                               .excludedThatDiffer = 79},
                 .differingNested = 257,
                 .worstNested = 2,
                 .differingNestedGradients = 287,
                 .worstNestedGradients = 225});
};

auto tProbe = nano::test("Canvas/Shadow/probe") = []
{
    checkShadows("Canvas/Shadow/probe",
                 "s1-probe1",
                 "sp",
                 {.differing = 116,
                  .worst = 8,
                  .excludedPixels = 324039,
                  .excludedThatDiffer = 4632,
                  .differingInState = 1077,
                  .worstInState = 1});
};

auto tHeldOut = nano::test("Canvas/Shadow/heldOut") = []
{
    checkShadows("Canvas/Shadow/heldOut",
                 "s1-heldout1",
                 "sh",
                 {.differing = 203,
                  .worst = 255,
                  .excludedPixels = 361423,
                  .excludedThatDiffer = 5813,
                  .differingInState = 630,
                  .worstInState = 6});
};
} // namespace CanvasShadowTests
