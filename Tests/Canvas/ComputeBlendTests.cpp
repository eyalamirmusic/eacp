#include "Common.h"
#include "ComputeCommon.h"

#include <eacp/CanvasGPU/BlendKernels.h>
#include <eacp/Core/Utils/Random.h>

using namespace CanvasTesting;

namespace ComputeBlendTests
{
using CanvasGPU::Backend;
using CanvasGPU::ComputeCanvas;

constexpr auto modeCount = 28;

std::uint32_t packed(Rgba8 pixel)
{
    return (std::uint32_t) pixel.r | ((std::uint32_t) pixel.g << 8)
           | ((std::uint32_t) pixel.b << 16) | ((std::uint32_t) pixel.a << 24);
}

// Canvas::blend, Canvas::blendShading with a global alpha, or a layer's landing:
// Canvas::blendLayer, and faded Canvas::blendShading.
enum class Rule
{
    solid,
    shading,
    layer
};

struct BlendCase
{
    Rgba8 destination;
    Rgba8 source;
    int coverage = 255;
    int alpha = 255;
    ClipEdges edges = ClipEdges::hard;

    bool isFaded() const { return alpha < 255; }
};

struct BlendCases
{
    void add(const BlendCase& one) { cases.add(one); }

    Vector<std::uint32_t> results(Backend backend) const
    {
        auto operands = Vector<std::uint32_t> {};

        for (const auto& one: cases)
        {
            operands.add(packed(one.destination));
            operands.add(packed(one.source));

            if (rule != Rule::solid)
                operands.add((std::uint32_t) one.alpha);

            operands.add((std::uint32_t) one.coverage);
            operands.add(CanvasGPU::blendNumber(mode));

            if (rule == Rule::layer)
                operands.add(
                    CanvasGPU::landsByLayerRule(mode, one.isFaded(), one.edges)
                        ? 1u
                        : 0u);
        }

        if (rule == Rule::layer)
            return CanvasGPU::runLayerArithmetic(backend, operands);

        return rule == Rule::shading
                   ? CanvasGPU::runShadingArithmetic(backend, operands)
                   : CanvasGPU::runBlendArithmetic(backend, operands);
    }

    std::uint32_t expected(const BlendCase& one) const
    {
        if (rule == Rule::layer && !one.isFaded())
            return packed(blendLayer(
                one.destination, one.source, one.coverage, one.edges, mode));

        if (rule != Rule::solid)
            return packed(blendShading(
                one.destination, one.source, one.alpha, one.coverage, mode));

        return packed(blend(one.destination, one.source, one.coverage, mode));
    }

    Rule rule;
    BlendMode mode;
    Vector<BlendCase> cases;
};

// Every combination of edge values for a channel and its alpha, in the source
// and the destination, valid as premultiplied or not.
void addEdges(BlendCases& cases,
              const Vector<int>& coverages,
              const Vector<int>& alphas)
{
    constexpr std::uint8_t edges[] = {0, 1, 2, 127, 128, 254, 255};

    for (auto alpha: alphas)
        for (auto coverage: coverages)
            for (auto sourceAlpha: edges)
                for (auto destinationAlpha: edges)
                    for (auto s: edges)
                        for (auto d: edges)
                            cases.add({{d, s, 255, destinationAlpha},
                                       {s, d, 128, sourceAlpha},
                                       coverage,
                                       alpha});
}

void addOpaquePairs(BlendCases& cases)
{
    for (auto s = 0; s < 256; ++s)
        for (auto d = 0; d < 256; ++d)
        {
            auto source = (std::uint8_t) s;
            auto destination = (std::uint8_t) d;
            cases.add({{destination, source, (std::uint8_t) (s ^ d), 255},
                       {source, destination, (std::uint8_t) (s + d), 255}});
        }
}

// Every pair of premultiplied channel values under a few pairs of alphas.
void addTranslucentPairs(BlendCases& cases)
{
    struct Alphas
    {
        int source = 255;
        int destination = 255;
    };

    for (auto alphas: {Alphas {255, 210},
                       Alphas {255, 25},
                       Alphas {128, 255},
                       Alphas {200, 90},
                       Alphas {37, 201}})
        for (auto s = 0; s <= alphas.source; ++s)
            for (auto d = 0; d <= alphas.destination; ++d)
            {
                auto source = (std::uint8_t) s;
                auto destination = (std::uint8_t) d;
                cases.add({{destination,
                            (std::uint8_t) (alphas.destination - d),
                            0,
                            (std::uint8_t) alphas.destination},
                           {source,
                            source,
                            (std::uint8_t) (alphas.source - s),
                            (std::uint8_t) alphas.source}});
            }
}

void addSoftEdges(BlendCases& cases)
{
    auto hard = cases.cases;

    for (auto one: hard)
    {
        one.edges = ClipEdges::soft;
        cases.add(one);
    }
}

void addAlphasByCoverage(BlendCases& cases)
{
    for (auto alpha = 0; alpha < 256; ++alpha)
        for (auto coverage = 1; coverage < 256; ++coverage)
            cases.add({{40, 200, 0, 220}, {250, 90, 3, 251}, coverage, alpha});
}

// Premultiplied pixels, for every pair of alphas and at random.
void addRandom(BlendCases& cases, int perAlphaPair, int count)
{
    auto random = Random {20261224u + CanvasGPU::blendNumber(cases.mode)};
    auto pixel = [&](int alpha) -> Rgba8
    {
        auto channel = [&] { return (std::uint8_t) random.get(0, alpha); };
        return {channel(), channel(), channel(), (std::uint8_t) alpha};
    };

    for (auto sourceAlpha = 0; sourceAlpha < 256; ++sourceAlpha)
        for (auto destinationAlpha = 0; destinationAlpha < 256; ++destinationAlpha)
            for (auto i = 0; i < perAlphaPair; ++i)
                cases.add({pixel(destinationAlpha), pixel(sourceAlpha)});

    for (auto i = 0; i < count; ++i)
        cases.add({pixel(random.get(0, 255)),
                   pixel(random.get(0, 255)),
                   random.get(1, 255),
                   cases.rule == Rule::shading ? random.get(0, 255) : 255});

    if (cases.rule == Rule::layer)
        for (auto i = 0; i < count / 4; ++i)
            cases.add({pixel(random.get(0, 255)),
                       pixel(random.get(0, 255)),
                       random.get(1, 255),
                       random.get(0, 254)});
}

enum class Density
{
    quick,
    full
};

BlendCases casesOf(Rule rule, BlendMode mode, Density density)
{
    auto cases = BlendCases {rule, mode, {}};
    auto isFull = density == Density::full;

    if (rule != Rule::shading)
        addEdges(cases, {1, 2, 101, 128, 254, 255}, {255});
    else if (isFull)
        addEdges(cases, {1, 2, 101, 128, 254, 255}, {0, 1, 127, 254, 255});
    else
        addEdges(cases, {1, 101, 255}, {0, 1, 128, 255});

    addRandom(cases, isFull ? 2 : 0, isFull ? 200000 : 4000);

    if (isFull)
        addOpaquePairs(cases);

    if (isFull && rule == Rule::shading)
        addAlphasByCoverage(cases);

    if (isFull && rule == Rule::layer)
        addTranslucentPairs(cases);

    if (rule == Rule::layer && mode == BlendMode::destinationAtop)
        addSoftEdges(cases);

    return cases;
}

void checkArithmetic(const std::string& test,
                     Backend backend,
                     Rule rule,
                     Density density)
{
    if (backend == Backend::device && !ComputeCanvas::hasDevice())
    {
        reportSkipped(test, "no GPU adapter");
        return;
    }

    if (backend == Backend::device)
        CanvasComputeCommon::requireAdapter();

    auto total = 0;
    auto differing = 0;

    for (auto number = 0; number < modeCount; ++number)
    {
        auto cases = casesOf(rule, *blendModeNamed(number), density);
        auto results = cases.results(backend);
        auto differs = 0;

        for (auto i = 0; i < cases.cases.size(); ++i)
        {
            const auto& one = cases.cases[i];
            auto expected = cases.expected(one);

            if (results[i] != expected && differs++ == 0)
                Console::print(Strings::format(
                    "mode {}: {:08x} over {:08x} at {} and alpha {}: "
                    "{:08x} instead of {:08x}",
                    number,
                    packed(one.source),
                    packed(one.destination),
                    one.coverage,
                    one.alpha,
                    results[i],
                    expected));
        }

        nano::check(differs == 0,
                    "mode " + std::to_string(number) + " matches eacp-canvas");
        total += cases.cases.size();
        differing += differs;
    }

    Console::print(Strings::format("[exact] {} on {}: {} cases, {} differ",
                                   test,
                                   backend == Backend::device
                                       ? "device " + ComputeCanvas::deviceName()
                                       : "executor",
                                   total,
                                   differing));
}

auto tQuickExecutorArithmetic =
    nano::test("Canvas/Compute/quick/executorBlendArithmetic") = []
{
    checkArithmetic("Canvas/Compute/quick/executorBlendArithmetic",
                    Backend::executor,
                    Rule::solid,
                    Density::quick);
};

auto tQuickDeviceArithmetic =
    nano::test("Canvas/Compute/quick/deviceBlendArithmetic") = []
{
    checkArithmetic("Canvas/Compute/quick/deviceBlendArithmetic",
                    Backend::device,
                    Rule::solid,
                    Density::quick);
};

auto tExecutorArithmetic = nano::test("Canvas/Compute/executorBlendArithmetic") = []
{
    checkArithmetic("Canvas/Compute/executorBlendArithmetic",
                    Backend::executor,
                    Rule::solid,
                    Density::full);
};

auto tDeviceArithmetic = nano::test("Canvas/Compute/deviceBlendArithmetic") = []
{
    checkArithmetic("Canvas/Compute/deviceBlendArithmetic",
                    Backend::device,
                    Rule::solid,
                    Density::full);
};

auto tQuickExecutorShading =
    nano::test("Canvas/Compute/quick/executorShadingArithmetic") = []
{
    checkArithmetic("Canvas/Compute/quick/executorShadingArithmetic",
                    Backend::executor,
                    Rule::shading,
                    Density::quick);
};

auto tQuickDeviceShading =
    nano::test("Canvas/Compute/quick/deviceShadingArithmetic") = []
{
    checkArithmetic("Canvas/Compute/quick/deviceShadingArithmetic",
                    Backend::device,
                    Rule::shading,
                    Density::quick);
};

auto tExecutorShading = nano::test("Canvas/Compute/executorShadingArithmetic") = []
{
    checkArithmetic("Canvas/Compute/executorShadingArithmetic",
                    Backend::executor,
                    Rule::shading,
                    Density::full);
};

auto tDeviceShading = nano::test("Canvas/Compute/deviceShadingArithmetic") = []
{
    checkArithmetic("Canvas/Compute/deviceShadingArithmetic",
                    Backend::device,
                    Rule::shading,
                    Density::full);
};

auto tQuickExecutorLayer =
    nano::test("Canvas/Compute/quick/executorLayerArithmetic") = []
{
    checkArithmetic("Canvas/Compute/quick/executorLayerArithmetic",
                    Backend::executor,
                    Rule::layer,
                    Density::quick);
};

auto tQuickDeviceLayer =
    nano::test("Canvas/Compute/quick/deviceLayerArithmetic") = []
{
    checkArithmetic("Canvas/Compute/quick/deviceLayerArithmetic",
                    Backend::device,
                    Rule::layer,
                    Density::quick);
};

auto tExecutorLayer = nano::test("Canvas/Compute/executorLayerArithmetic") = []
{
    checkArithmetic("Canvas/Compute/executorLayerArithmetic",
                    Backend::executor,
                    Rule::layer,
                    Density::full);
};

auto tDeviceLayer = nano::test("Canvas/Compute/deviceLayerArithmetic") = []
{
    checkArithmetic("Canvas/Compute/deviceLayerArithmetic",
                    Backend::device,
                    Rule::layer,
                    Density::full);
};
} // namespace ComputeBlendTests
