#include "Common.h"
#include "ComputeCommon.h"

#include <eacp/CanvasGPU/GradientKernels.h>

#include <chrono>
#include <random>

using namespace CanvasTesting;

namespace ComputeGradientTests
{
using CanvasGPU::Backend;
using CanvasGPU::ComputeCanvas;
using CanvasGPU::GradientArithmeticKernel;
using CanvasGPU::PreparedGradient;

std::string backendName(Backend backend)
{
    return backend == Backend::device ? "device " + ComputeCanvas::deviceName()
                                      : "executor";
}

bool canRun(const std::string& test, Backend backend)
{
    if (backend == Backend::device && !ComputeCanvas::hasDevice())
    {
        reportSkipped(test, "no GPU adapter");
        return false;
    }

    if (backend == Backend::device)
        CanvasComputeCommon::requireAdapter();

    return true;
}

// 128-bit unsigned values from 32-bit limbs, for references that MSVC can
// build without __int128.
struct Wide
{
    std::uint64_t high = 0;
    std::uint64_t low = 0;
};

Wide productOf(std::uint64_t a, std::uint64_t b)
{
    auto a0 = a & 0xffffffffu;
    auto a1 = a >> 32;
    auto b0 = b & 0xffffffffu;
    auto b1 = b >> 32;
    auto low = a0 * b0;
    auto cross0 = a1 * b0;
    auto cross1 = a0 * b1;
    auto middle = (low >> 32) + (cross0 & 0xffffffffu) + (cross1 & 0xffffffffu);
    return {a1 * b1 + (cross0 >> 32) + (cross1 >> 32) + (middle >> 32),
            (low & 0xffffffffu) | (middle << 32)};
}

std::uint64_t magnitudeOf(std::int64_t v)
{
    return v < 0 ? 0 - (std::uint64_t) v : (std::uint64_t) v;
}

Wide squareOf(std::int64_t v)
{
    return productOf(magnitudeOf(v), magnitudeOf(v));
}

Wide sumOf(Wide a, Wide b)
{
    auto low = a.low + b.low;
    return {a.high + b.high + (low < a.low ? 1u : 0u), low};
}

bool isBelow(Wide a, Wide b)
{
    return a.high < b.high || (a.high == b.high && a.low < b.low);
}

Wide differenceOf(Wide a, Wide b)
{
    return {a.high - b.high - (a.low < b.low ? 1u : 0u), a.low - b.low};
}

void addWide(Vector<std::uint32_t>& words, std::uint64_t value)
{
    words.add((std::uint32_t) value);
    words.add((std::uint32_t) (value >> 32));
}

void addValue(Vector<std::uint32_t>& words, Wide value)
{
    addWide(words, value.low);
    words.add((std::uint32_t) value.high);
}

void padCase(Vector<std::uint32_t>& words)
{
    while (words.size() % 8 != 0)
        words.add(0u);
}

std::uint64_t resultAt(const Vector<std::uint32_t>& results, int i)
{
    return results[4 * i] | ((std::uint64_t) results[4 * i + 1] << 32);
}

struct Generator
{
    explicit Generator(std::uint64_t seed)
        : engine(seed)
    {
    }

    // A value below 2^bits, its bit count itself random so small values
    // appear as often as large ones.
    std::uint64_t below(int bits)
    {
        auto width = (int) (engine() % (std::uint64_t) (bits + 1));
        auto value = engine();
        return width == 0 ? 0 : value >> (64 - width);
    }

    std::int64_t signedBelow(int bits)
    {
        auto value = (std::int64_t) below(bits);
        return engine() % 2 == 0 ? value : -value;
    }

    Wide wideBelow(int bits)
    {
        auto highBits = std::max(bits - 64, 0);
        auto value = Wide {below(highBits), engine()};

        if (bits < 64)
            value = {0, below(bits)};
        else if (engine() % 4 == 0)
            value.high = (std::uint64_t {1} << highBits) - 1;

        return value;
    }

    std::mt19937_64 engine;
};

struct ArithmeticCheck
{
    int cases = 0;
    int mismatches = 0;
    std::string firstMismatch;

    void compare(bool same, const std::string& what)
    {
        ++cases;

        if (!same && mismatches++ == 0)
            firstMismatch = what;
    }
};

void reportArithmetic(const std::string& test,
                      const std::string& operation,
                      Backend backend,
                      const ArithmeticCheck& check)
{
    Console::print(Strings::format("[exact] {} {} on {}: {} cases, {} differ {}",
                                   test,
                                   operation,
                                   backendName(backend),
                                   check.cases,
                                   check.mismatches,
                                   check.firstMismatch));
    nano::check(check.cases > 0, "there are cases");
    nano::check(check.mismatches == 0, operation + " matches the CPU reference");
}

void checkAffine(const std::string& test, Backend backend, int count)
{
    auto generator = Generator {11};
    auto affines = Vector<Canvas::RadialGradientCells::Affine> {};
    auto places = Vector<std::pair<int, int>> {};

    for (auto i = 0; i < count; ++i)
    {
        auto affine =
            Canvas::RadialGradientCells::Affine {generator.signedBelow(46),
                                                 generator.signedBelow(46),
                                                 generator.signedBelow(61)};

        if (i < 8)
        {
            auto most = (std::int64_t {1} << 46) - 1;
            auto side = (i & 1) != 0 ? -1 : 1;
            affine = {side * most,
                      (i & 2) != 0 ? -most : most,
                      (i & 4) != 0 ? -(std::int64_t {1} << 61) + 1
                                   : (std::int64_t {1} << 61) - 1};
        }

        affines.add(affine);
        places.add({(int) generator.below(15), (int) generator.below(15)});
    }

    auto operands = Vector<std::uint32_t> {};

    for (auto i = 0; i < count; ++i)
    {
        addWide(operands, (std::uint64_t) affines[i].perColumn);
        addWide(operands, (std::uint64_t) affines[i].perRow);
        addWide(operands, (std::uint64_t) affines[i].atOrigin);
        operands.add((std::uint32_t) places[i].first);
        operands.add((std::uint32_t) places[i].second);
    }

    auto results = CanvasGPU::runGradientArithmetic(
        backend, GradientArithmeticKernel::affineOperation, operands);
    auto check = ArithmeticCheck {};

    for (auto i = 0; i < count; ++i)
    {
        auto expected = affines[i].at(places[i].first, places[i].second);
        auto got = (std::int64_t) resultAt(results, i);
        check.compare(
            got == expected,
            Strings::format("affine case {}: {} instead of {}", i, got, expected));
    }

    reportArithmetic(test, "affine", backend, check);
}

void checkSides(const std::string& test, Backend backend, int count)
{
    auto generator = Generator {12};
    auto values = Vector<std::array<std::int64_t, 3>> {};
    auto most = (std::int64_t {1} << 46) - 1;

    values.add({0, 0, 0});
    values.add({most, most, 0});
    values.add({0, 0, -most});
    values.add({-most, 0, most});
    values.add({3, 4, 5});
    values.add({3, 4, -6});

    while ((int) values.size() < count)
        values.add({generator.signedBelow(46),
                    generator.signedBelow(46),
                    generator.signedBelow(46)});

    auto operands = Vector<std::uint32_t> {};

    for (const auto& v: values)
    {
        for (auto part: v)
            addWide(operands, (std::uint64_t) part);

        padCase(operands);
    }

    auto results = CanvasGPU::runGradientArithmetic(
        backend, GradientArithmeticKernel::sidesOperation, operands);
    auto check = ArithmeticCheck {};

    for (auto i = 0; i < (int) values.size(); ++i)
    {
        auto sum = sumOf(squareOf(values[i][0]), squareOf(values[i][1]));
        auto squared = squareOf(values[i][2]);
        auto negative = isBelow(sum, squared);
        auto size =
            negative ? differenceOf(squared, sum) : differenceOf(sum, squared);
        auto same = results[4 * i] == (std::uint32_t) size.low
                    && results[4 * i + 1] == (std::uint32_t) (size.low >> 32)
                    && results[4 * i + 2] == (std::uint32_t) size.high
                    && results[4 * i + 3] == (negative ? 1u : 0u);
        check.compare(same, Strings::format("sides case {}", i));
    }

    reportArithmetic(test, "sides", backend, check);
}

Vector<Wide> squareRootCases(int count)
{
    auto generator = Generator {13};
    auto cases = Vector<Wide> {{0, 0}, {0, 1}, {0, 2}, {0, 3}, {0, 4}, {0, 5}};
    cases.add({0xffffffffu, ~std::uint64_t {0}});

    for (auto root: {std::uint64_t {1} << 24,
                     (std::uint64_t {1} << 32) + 7,
                     (std::uint64_t {1} << 47) + 12345,
                     (std::uint64_t {1} << 48) - 1})
    {
        auto square = productOf(root, root);
        cases.add(square);
        cases.add(sumOf(square, {0, root}));
        cases.add(sumOf(square, {0, root + 1}));
        cases.add(differenceOf(square, {0, 1}));
    }

    while ((int) cases.size() < count)
        cases.add(generator.wideBelow(96));

    return cases;
}

void checkSquareRoot(const std::string& test, Backend backend, int count)
{
    auto cases = squareRootCases(count);
    auto operands = Vector<std::uint32_t> {};

    for (auto value: cases)
    {
        addValue(operands, value);
        padCase(operands);
    }

    auto results = CanvasGPU::runGradientArithmetic(
        backend, GradientArithmeticKernel::squareRootOperation, operands);
    auto check = ArithmeticCheck {};

    for (auto i = 0; i < (int) cases.size(); ++i)
    {
        auto expected = Canvas::roundedSquareRoot(cases[i].high, cases[i].low);
        auto got = resultAt(results, i);
        check.compare(got == expected,
                      Strings::format("square root of {} * 2^64 + {}: {} instead "
                                      "of {}",
                                      cases[i].high,
                                      cases[i].low,
                                      got,
                                      expected));
    }

    reportArithmetic(test, "square root", backend, check);
}

void checkQuotient(const std::string& test, Backend backend, int count)
{
    auto generator = Generator {14};
    auto most = (std::uint64_t {1} << 47) - 1;
    auto cases = Vector<std::pair<Wide, std::uint64_t>> {
        {{0, 0}, 1},
        {{0, 1}, 2},
        {{0, 3}, 2},
        {{0, std::uint64_t {1} << 47}, 1},
        {{0, (std::uint64_t {1} << 47) - 1}, 1},
        {{0xffffffffu, ~std::uint64_t {0}}, most},
        {{0xffffffffu, ~std::uint64_t {0}}, 1},
        {{0, most}, most},
        {{0, 2 * most - 1}, most - 1}};

    while ((int) cases.size() < count)
    {
        auto divisor = std::max<std::uint64_t>(generator.below(47), 1);
        auto value = generator.wideBelow(96);

        if (generator.engine() % 2 == 0)
        {
            auto product = productOf(divisor, generator.below(48));
            value = sumOf(product, {0, divisor / 2 + generator.engine() % 2});

            if (value.high >= (std::uint64_t {1} << 32))
                value.high &= 0xffffffffu;
        }

        cases.add({value, divisor});
    }

    auto operands = Vector<std::uint32_t> {};

    for (const auto& [value, divisor]: cases)
    {
        addValue(operands, value);
        addWide(operands, divisor);
        padCase(operands);
    }

    auto results = CanvasGPU::runGradientArithmetic(
        backend, GradientArithmeticKernel::quotientOperation, operands);
    auto check = ArithmeticCheck {};

    for (auto i = 0; i < (int) cases.size(); ++i)
    {
        const auto& [value, divisor] = cases[i];
        auto expected = Canvas::roundedQuotient(value.high, value.low, divisor);
        auto got = resultAt(results, i);
        check.compare(got == expected,
                      Strings::format("quotient of {} * 2^64 + {} by {}: {} "
                                      "instead of {}",
                                      value.high,
                                      value.low,
                                      divisor,
                                      got,
                                      expected));
    }

    reportArithmetic(test, "quotient", backend, check);
}

void checkDivide(const std::string& test, Backend backend, int count)
{
    auto generator = Generator {15};
    auto most = (std::int64_t {1} << 62) - 1;
    auto divisorMost = (std::uint32_t {1} << 30) - 1;
    auto cases = Vector<std::pair<std::int64_t, std::uint32_t>> {};

    for (auto value: {std::int64_t {0}, std::int64_t {-1}, most, -most})
        for (auto divisor: {1u, divisorMost})
            cases.add({value, divisor});

    for (auto value: {-5, 5, -256, -257})
        cases.add({value, 256u});

    while ((int) cases.size() < count)
        cases.add({generator.signedBelow(62),
                   std::max<std::uint32_t>((std::uint32_t) generator.below(30), 1)});

    auto operands = Vector<std::uint32_t> {};

    for (const auto& [value, divisor]: cases)
    {
        addWide(operands, (std::uint64_t) value);
        operands.add(divisor);
        padCase(operands);
    }

    auto results = CanvasGPU::runGradientArithmetic(
        backend, GradientArithmeticKernel::divideOperation, operands);
    auto check = ArithmeticCheck {};

    for (auto i = 0; i < (int) cases.size(); ++i)
    {
        const auto& [value, divisor] = cases[i];
        auto expected = value / (std::int64_t) divisor;
        auto got = (std::int64_t) resultAt(results, i);
        check.compare(
            got == expected,
            Strings::format(
                "{} / {}: {} instead of {}", value, divisor, got, expected));
    }

    reportArithmetic(test, "division", backend, check);
}

void checkArithmetic(const std::string& test, Backend backend, int count)
{
    if (!canRun(test, backend))
        return;

    checkAffine(test, backend, count);
    checkSides(test, backend, count);
    checkSquareRoot(test, backend, count);
    checkQuotient(test, backend, count);
    checkDivide(test, backend, count);
}

auto tQuickExecutorArithmetic =
    nano::test("Canvas/Compute/quick/executorGradientArithmetic") = []
{
    checkArithmetic(
        "Canvas/Compute/quick/executorGradientArithmetic", Backend::executor, 20000);
};

auto tQuickDeviceArithmetic =
    nano::test("Canvas/Compute/quick/deviceGradientArithmetic") = []
{
    checkArithmetic(
        "Canvas/Compute/quick/deviceGradientArithmetic", Backend::device, 20000);
};

Vector<std::uint32_t> packedOf(const ColorBitmap& bitmap)
{
    auto words = Vector<std::uint32_t> {};
    words.reserve(bitmap.pixels.size());

    for (const auto& pixel: bitmap.pixels)
        words.add((std::uint32_t) pixel.r | ((std::uint32_t) pixel.g << 8)
                  | ((std::uint32_t) pixel.b << 16)
                  | ((std::uint32_t) pixel.a << 24));

    return words;
}

Vector<std::uint32_t> clipWordsOf(const Mask& coverage)
{
    auto words = Vector<std::uint32_t> {};
    words.reserve(coverage.pixels.size());

    for (auto value: coverage.pixels)
        words.add(value);

    return words;
}

bool coversEverything(const Mask& coverage)
{
    return std::all_of(coverage.pixels.begin(),
                       coverage.pixels.end(),
                       [](std::uint8_t value) { return value == 255; });
}

std::string blendName(BlendMode mode)
{
    switch (mode)
    {
        case BlendMode::normal:
            return "normal";
        case BlendMode::copy:
            return "copy";
        case BlendMode::clear:
            return "clear";
        default:
            return "other blends";
    }
}

struct DrawCounts
{
    int draws = 0;
    int identical = 0;
    int drawsNothing = 0;
    int unsupported = 0;
    std::string firstDifference;
    std::string firstUnsupported;

    // Drawn gradients by what their records select.
    std::map<std::string, int> features;

    void tally(const Vector<std::uint32_t>& record)
    {
        namespace Field = CanvasGPU::GradientRecord;
        auto flags = record[Field::flags];
        ++features[record[Field::kind] == 0 ? "linear" : "radial"];
        ++features[std::array {"plain columns",
                               "constant-row columns",
                               "halved columns"}[record[Field::columnMode] % 3]];
        ++features[blendName((BlendMode) record[Field::blend])];

        if ((flags & Field::touchingBit) != 0)
            ++features["touching"];

        if ((flags & Field::clipBit) != 0)
            ++features["clipped"];

        if ((flags & (Field::beforeStartBit | Field::afterEndBit)) != 0)
            ++features["extended"];

        if (record[Field::alpha] != 255)
            ++features["faded"];
    }

    std::string featureList() const
    {
        auto list = std::string {};

        for (const auto& [name, count]: features)
            list +=
                Strings::format("{}{} {}", list.empty() ? "" : ", ", count, name);

        return list;
    }
};

// ColorCanvas, with every gradient also drawn by GradientRenderer from the same
// bitmap, clip, alpha and blend, and the bytes compared before the scene goes
// on.
class GradientCheckingCanvas
{
public:
    GradientCheckingCanvas(int width,
                           int height,
                           CanvasGPU::GradientRenderer& rendererToUse,
                           DrawCounts& countsToUse,
                           std::string sceneToUse)
        : canvas(width, height)
        , renderer(rendererToUse)
        , counts(countsToUse)
        , scene(std::move(sceneToUse))
    {
    }

    void setFillColor(double red, double green, double blue, double alpha = 1.0)
    {
        canvas.setFillColor(red, green, blue, alpha);
    }

    void setStrokeColor(double red, double green, double blue, double alpha = 1.0)
    {
        canvas.setStrokeColor(red, green, blue, alpha);
    }

    void setAlpha(double alpha) { canvas.setAlpha(alpha); }
    void setBlendMode(BlendMode mode) { canvas.setBlendMode(mode); }

    void fill(const Path& path, FillRule rule = FillRule::nonZero)
    {
        canvas.fill(path, rule);
    }

    void fillRect(const Rect& rect) { canvas.fillRect(rect); }

    void stroke(const Path& path,
                const StrokeStyle& style,
                const Transform& transform = {})
    {
        canvas.stroke(path, style, transform);
    }

    void fillGlyph(const Path& outline, const GlyphStyle& style, Point pen)
    {
        canvas.fillGlyph(outline, style, pen);
    }

    void clip(const Path& path, FillRule rule = FillRule::nonZero)
    {
        canvas.clip(path, rule);
    }

    void save() { canvas.save(); }
    void restore() { canvas.restore(); }

    void drawLinearGradient(const Vector<GradientStop>& stops,
                            Point start,
                            Point end,
                            GradientExtent extent,
                            const Transform& transform = {})
    {
        check(
            [&](const CanvasGPU::GradientPaint& paint)
            {
                return CanvasGPU::prepareLinearGradient(
                    stops, start, end, extent, transform, paint, width(), height());
            },
            [&]
            { canvas.drawLinearGradient(stops, start, end, extent, transform); });
    }

    void drawRadialGradient(const Vector<GradientStop>& stops,
                            Point startCentre,
                            double startRadius,
                            Point endCentre,
                            double endRadius,
                            GradientExtent extent,
                            const Transform& transform = {})
    {
        check(
            [&](const CanvasGPU::GradientPaint& paint)
            {
                return CanvasGPU::prepareRadialGradient(stops,
                                                        startCentre,
                                                        startRadius,
                                                        endCentre,
                                                        endRadius,
                                                        extent,
                                                        transform,
                                                        paint,
                                                        width(),
                                                        height());
            },
            [&]
            {
                canvas.drawRadialGradient(stops,
                                          startCentre,
                                          startRadius,
                                          endCentre,
                                          endRadius,
                                          extent,
                                          transform);
            });
    }

private:
    int width() const { return canvas.getBitmap().width; }
    int height() const { return canvas.getBitmap().height; }

    template <typename Prepare, typename DrawOnCpu>
    void check(Prepare&& prepare, DrawOnCpu&& drawOnCpu)
    {
        auto coverage = canvas.getClipCoverage();
        auto paint =
            CanvasGPU::GradientPaint {.clipBox = canvas.getClipPixelBox(),
                                      .clipped = !coversEverything(coverage),
                                      .globalAlpha = canvas.getAlpha(),
                                      .mode = canvas.getBlendMode()};
        auto prepared = prepare(paint);
        auto before = packedOf(canvas.getBitmap());
        drawOnCpu();
        auto expected = packedOf(canvas.getBitmap());
        auto index = counts.draws++;

        if (prepared.status == PreparedGradient::Status::unsupported)
        {
            if (counts.unsupported++ == 0)
                counts.firstUnsupported = scene + ": " + prepared.reason;

            return;
        }

        auto got = before;

        if (prepared.status == PreparedGradient::Status::draws)
        {
            counts.tally(prepared.draw.record);
            renderer.draw(
                prepared.draw, got, clipWordsOf(coverage), width(), height());
        }
        else
            ++counts.drawsNothing;

        if (got == expected)
        {
            ++counts.identical;
            return;
        }

        if (!counts.firstDifference.empty())
            return;

        for (auto i = 0; i < (int) got.size(); ++i)
            if (got[i] != expected[i])
            {
                counts.firstDifference = Strings::format(
                    "{} gradient {} at ({}, {} from the top): {:08x} instead of "
                    "{:08x}",
                    scene,
                    index,
                    i % width(),
                    i / width(),
                    got[i],
                    expected[i]);
                break;
            }
    }

    ColorCanvas canvas;
    CanvasGPU::GradientRenderer& renderer;
    DrawCounts& counts;
    std::string scene;
};

struct Recording
{
    std::string name;
    Vector<Scene> scenes;
    Records records;
};

// Every g2- recording in EACP_CANVAS_HELDOUT_DIR and the held-out ones in every
// blend mode.
const Vector<Recording>& gradientRecordings()
{
    static const auto recordings = []
    {
        auto found = Vector<Recording> {};
        auto directory =
            dataDirectory("EACP_CANVAS_HELDOUT_DIR", EACP_CANVAS_HELDOUT_DIR);

        if (!directory)
            return found;

        auto names = Vector<std::string> {};

        for (auto set = 1; set <= 4; ++set)
            names.add("g2-heldout" + std::to_string(set));

        for (auto probe = 1; probe <= 23; ++probe)
            names.add("g2-probe" + std::to_string(probe));

        for (auto set = 1; set <= 3; ++set)
            names.add("b" + std::to_string(set) + "-heldout1");

        for (const auto& name: names)
        {
            auto scenes = readScenes(*directory / (name + ".txt"));
            auto records = readRecords(*directory / (name + ".bin"));

            if (!scenes.empty() && !records.empty())
                found.add({name, std::move(scenes), std::move(records)});
        }

        return found;
    }();

    return recordings;
}

void checkGradients(const std::string& test, Backend backend, int stride)
{
    if (!canRun(test, backend))
        return;

    const auto& recordings = gradientRecordings();

    if (recordings.empty())
    {
        reportSkipped(test, "no gradient recordings; set EACP_CANVAS_HELDOUT_DIR");
        return;
    }

    auto renderer = CanvasGPU::GradientRenderer {backend};
    auto counts = DrawCounts {};
    auto scenes = 0;
    auto started = std::chrono::steady_clock::now();

    for (const auto& recording: recordings)
    {
        auto colorScenes = 0;

        for (const auto& scene: recording.scenes)
        {
            if (!isColorFormat(scene.format) || colorScenes++ % stride != 0)
                continue;

            auto canvas = GradientCheckingCanvas {scene.width,
                                                  scene.height,
                                                  renderer,
                                                  counts,
                                                  recording.name + " " + scene.name};

            if (replayOn(canvas, scene, recording.records))
                ++scenes;
        }
    }

    auto seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - started)
            .count();
    auto compared = counts.draws - counts.unsupported;
    Console::print(Strings::format(
        "[exact] {} on {}: {} scenes, {} gradients, {} identical ({} drawing "
        "nothing), {} submissions, {:.2f} s {}",
        test,
        backendName(backend),
        scenes,
        counts.draws,
        counts.identical,
        counts.drawsNothing,
        renderer.submissions(),
        seconds,
        counts.firstDifference));

    Console::print(Strings::format("[drawn] {}: {}", test, counts.featureList()));

    if (counts.unsupported > 0)
        Console::print(
            Strings::format("[unsupported gradients] {}: {}, the first {}",
                            test,
                            counts.unsupported,
                            counts.firstUnsupported));

    nano::check(compared > 0, "there are gradients the kernel draws");
    nano::check(counts.identical == compared, "every gradient is identical");
}

auto tExecutorGradients = nano::test("Canvas/Compute/executorGradients") = []
{ checkGradients("Canvas/Compute/executorGradients", Backend::executor, 1); };

auto tDeviceGradients = nano::test("Canvas/Compute/deviceGradients") = []
{ checkGradients("Canvas/Compute/deviceGradients", Backend::device, 1); };

auto tQuickExecutorGradients =
    nano::test("Canvas/Compute/quick/executorGradients") = []
{ checkGradients("Canvas/Compute/quick/executorGradients", Backend::executor, 16); };

auto tQuickDeviceGradients = nano::test("Canvas/Compute/quick/deviceGradients") = []
{ checkGradients("Canvas/Compute/quick/deviceGradients", Backend::device, 4); };

// Gradients the kernel refuses rather than draws wrong, and gradients that draw
// nothing.
auto tQuickRefusals = nano::test("Canvas/Compute/quick/gradientRefusals") = []
{
    using Status = PreparedGradient::Status;
    auto stops =
        Vector<GradientStop> {{0.0, 1.0, 0.0, 0.0, 1.0}, {1.0, 0.0, 0.0, 1.0, 1.0}};
    auto paint = CanvasGPU::GradientPaint {.clipBox = PixelBox {0, 0, 64, 64}};

    auto longLinear = CanvasGPU::prepareLinearGradient(
        stops, {0.0, 0.0}, {1.0e7, 0.0}, {}, {}, paint, 64, 64);
    nano::check(longLinear.status == Status::drawsNothing,
                "a linear gradient over 2^22 cells draws nothing, as on the CPU");

    auto longRadial = CanvasGPU::prepareRadialGradient(
        stops, {0.0, 0.0}, 0.0, {0.0, 0.0}, 1.0e7, {}, {}, paint, 64, 64);
    nano::check(longRadial.status == Status::drawsNothing,
                "a radial gradient over 2^22 cells draws nothing, as on the CPU");

    auto widePaint =
        CanvasGPU::GradientPaint {.clipBox = PixelBox {0, 0, 1 << 15, 4}};
    auto wideRadial = CanvasGPU::prepareRadialGradient(
        stops, {10.0, 10.0}, 0.0, {10.0, 10.0}, 20.0, {}, {}, widePaint, 1 << 15, 4);
    nano::check(wideRadial.status == Status::unsupported,
                "a radial gradient on a bitmap 2^15 wide is refused");

    auto emptyClip = CanvasGPU::GradientPaint {.clipBox = {}, .clipped = true};
    auto clippedAway = CanvasGPU::prepareLinearGradient(
        stops, {0.0, 0.0}, {64.0, 0.0}, {}, {}, emptyClip, 64, 64);
    nano::check(clippedAway.status == Status::drawsNothing,
                "a gradient under a clip that touches nothing draws nothing");

    auto steepRadial = CanvasGPU::prepareRadialGradient(
        stops, {0.0, 0.0}, 0.0, {0.0, 0.0}, 0.001, {true, true}, {}, paint, 64, 64);
    nano::check(steepRadial.status == Status::unsupported,
                "a radial gradient whose values leave 2^22 cells is refused");

    auto noStops = CanvasGPU::prepareLinearGradient(
        {}, {0.0, 0.0}, {10.0, 0.0}, {}, {}, paint, 64, 64);
    nano::check(noStops.status == Status::drawsNothing, "no stops draw nothing");

    auto flattened = Transform {0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
    auto pointLinear = CanvasGPU::prepareLinearGradient(
        stops, {5.0, 5.0}, {5.0, 5.0}, {}, flattened, paint, 64, 64);
    nano::check(pointLinear.status == Status::drawsNothing,
                "a gradient of no length draws nothing");

    auto drawn = CanvasGPU::prepareLinearGradient(
        stops, {0.0, 0.0}, {64.0, 0.0}, {}, {}, paint, 64, 64);
    nano::check(drawn.status == Status::draws, "a plain gradient draws");
    nano::check(drawn.draw.ramp.size() == 2 * (GradientRamp::cellCountFor(64.0) + 2),
                "its ramp holds two words a cell and the ends");
};

// Full-canvas 1080p gradients, timed on the GPU and on the CPU, compared byte for
// byte.
void timeGradient(const std::string& test, const std::string& kind, bool radial)
{
    constexpr auto width = 1920;
    constexpr auto height = 1080;
    auto stops = Vector<GradientStop> {{0.0, 0.9, 0.2, 0.1, 1.0},
                                       {0.5, 0.1, 0.8, 0.3, 0.7},
                                       {1.0, 0.2, 0.1, 0.9, 1.0}};
    auto extent = GradientExtent {true, true};
    auto cpu = ColorCanvas {width, height};
    auto paint =
        CanvasGPU::GradientPaint {.clipBox = PixelBox {0, 0, width, height}};

    auto prepare = [&]
    {
        return radial ? CanvasGPU::prepareRadialGradient(stops,
                                                         {700.0, 400.0},
                                                         20.0,
                                                         {960.0, 540.0},
                                                         900.0,
                                                         extent,
                                                         {},
                                                         paint,
                                                         width,
                                                         height)
                      : CanvasGPU::prepareLinearGradient(stops,
                                                         {100.0, 50.0},
                                                         {1800.0, 1000.0},
                                                         extent,
                                                         {},
                                                         paint,
                                                         width,
                                                         height);
    };

    auto drawOnCpu = [&]
    {
        if (radial)
            cpu.drawRadialGradient(
                stops, {700.0, 400.0}, 20.0, {960.0, 540.0}, 900.0, extent);
        else
            cpu.drawLinearGradient(stops, {100.0, 50.0}, {1800.0, 1000.0}, extent);
    };

    auto renderer = CanvasGPU::GradientRenderer {Backend::device};
    auto target = Vector<std::uint32_t> {};
    target.resize(width * height, 0u);
    auto prepared = prepare();
    nano::check(prepared.status == PreparedGradient::Status::draws,
                "the gradient draws");

    if (prepared.status != PreparedGradient::Status::draws)
        return;

    renderer.draw(prepared.draw, target, {}, width, height);
    auto submissions = renderer.submissions();

    auto secondsOf = [](auto&& work)
    {
        auto started = std::chrono::steady_clock::now();
        work();
        return std::chrono::duration<double>(std::chrono::steady_clock::now()
                                             - started)
            .count();
    };

    // The median of five runs each.
    auto median = [](Vector<double> values)
    {
        std::sort(values.begin(), values.end());
        return values[values.size() / 2];
    };

    auto prepareSeconds = Vector<double> {};
    auto gpuSeconds = Vector<double> {};
    auto cpuSeconds = Vector<double> {};

    for (auto run = 0; run < 5; ++run)
    {
        auto again = PreparedGradient {};
        prepareSeconds.add(secondsOf([&] { again = prepare(); }));
        std::fill(target.begin(), target.end(), 0u);
        auto before = renderer.seconds();
        renderer.draw(again.draw, target, {}, width, height);
        gpuSeconds.add(renderer.seconds() - before);

        cpu = ColorCanvas {width, height};
        cpuSeconds.add(secondsOf(drawOnCpu));
    }

    Console::print(Strings::format(
        "[timing] {} {} 1920x1080 on {}: GPU {:.1f} ms in {} submissions (set-up "
        "{:.1f} ms), CPU {:.1f} ms",
        test,
        kind,
        backendName(Backend::device),
        1000 * median(gpuSeconds),
        submissions,
        1000 * median(prepareSeconds),
        1000 * median(cpuSeconds)));
    nano::check(target == packedOf(cpu.getBitmap()), kind + " is identical");
}

auto tDeviceTimings = nano::test("Canvas/Compute/deviceGradientTimings") = []
{
    constexpr auto test = "Canvas/Compute/deviceGradientTimings";

    if (!canRun(test, Backend::device))
        return;

    timeGradient(test, "linear", false);
    timeGradient(test, "radial", true);
};
} // namespace ComputeGradientTests
