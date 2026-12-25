#pragma once

#include "ComputeCanvas.h"

#include <eacp/GPU/GPU.h>

namespace eacp::CanvasGPU
{
// How the kernels take a blend mode.
constexpr unsigned blendNumber(Canvas::BlendMode mode)
{
    return (unsigned) mode;
}

// normal, copy and clear.
constexpr bool isBasicBlend(Canvas::BlendMode mode)
{
    return mode == Canvas::BlendMode::normal || mode == Canvas::BlendMode::copy
           || mode == Canvas::BlendMode::clear;
}

// A premultiplied pixel as the kernels hold it, red in the low byte.
constexpr std::uint32_t packedPixel(const Canvas::Rgba8& pixel)
{
    return (std::uint32_t) pixel.r | ((std::uint32_t) pixel.g << 8)
           | ((std::uint32_t) pixel.b << 16) | ((std::uint32_t) pixel.a << 24);
}

// A packed pixel of straight alpha premultiplied, rounded as Canvas::ImageRows does.
GPU::UInt premultiplied(const GPU::UInt& straight);

// Whether a transparency layer lands by advancedLayerBlend; otherwise it lands as a
// shading does, at the global alpha's byte. `isFaded`: a global alpha below 1.
bool landsByLayerRule(Canvas::BlendMode mode, bool isFaded, Canvas::ClipEdges edges);

// 64-bit sums and products as GPU functions, wrapping at 2^64 as the CPU's do. Values
// are little-endian words in two's complement.
struct WideArithmetic
{
    GPU::ShaderFunction<GPU::UInt2(GPU::UInt2, GPU::UInt2)> add64;
    GPU::ShaderFunction<GPU::UInt2(GPU::UInt, GPU::UInt)> multiply32;

    // An int64 times a uint32.
    GPU::ShaderFunction<GPU::UInt2(GPU::UInt2, GPU::UInt)> multiplyBy;
};

// Canvas::blend, Canvas::blendShading and Canvas::blendLayer in 32-bit integers on
// packed premultiplied pixels, red in the low byte, `mode` a blendNumber.
class BlendKernelBase : public GPU::ComputeProgram
{
protected:
    WideArithmetic defineWideArithmetic();

    struct Pixels
    {
        GPU::UInt destination;
        GPU::UInt source;
        GPU::UInt coverage;
        GPU::UInt mode;
    };

    GPU::UInt basicBlend(const Pixels& pixels);

    // Every mode that is not basic.
    GPU::UInt advancedBlend(const Pixels& pixels);

    GPU::UInt basicShadingBlend(const Pixels& pixels, const GPU::UInt& alpha);

    // Every mode that is not basic.
    GPU::UInt advancedShadingBlend(const Pixels& pixels, const GPU::UInt& alpha);

    // Canvas::blendLayer in the modes of landsByLayerRule.
    GPU::UInt advancedLayerBlend(const Pixels& pixels);

    // advancedLayerBlend where `byLayerRule` is not 0, else advancedShadingBlend.
    GPU::UInt advancedLanding(const Pixels& pixels,
                              const GPU::UInt& alpha,
                              const GPU::UInt& byLayerRule);

private:
    struct Channels;

    GPU::Int integer(int value);
    GPU::UInt fade(const GPU::UInt& pixel, const GPU::UInt& amount);
    Channels channelsOf(const Pixels& pixels);
    GPU::UInt porterDuffBlend(const Pixels& pixels, const Channels& channels);
    GPU::UInt separableBlend(const Pixels& pixels, const Channels& channels);
    GPU::UInt hslBlend(const Pixels& pixels, const Channels& channels);
    GPU::UInt porterDuffLayerBlend(const Pixels& pixels, const Channels& channels);
    GPU::UInt separableLayerBlend(const Pixels& pixels, const Channels& channels);
    GPU::Int overlapOf(const Channels& channels, int channel, const GPU::UInt& mode);
};

// One Canvas::blend per thread, for tests: (destination, source, coverage,
// mode) in, a pixel out.
struct BlendArithmeticKernel final : BlendKernelBase
{
    static constexpr int operandWords = 4;

    BlendArithmeticKernel();

    void define() override;

    GPU::Uniform<GPU::UIntInputBuffer> operands;
    GPU::Uniform<GPU::UIntOutputBuffer> results;
    GPU::Uniform<GPU::UInt> count;

    EACP_SHADER(operands, results, count)
};

// Runs BlendArithmeticKernel over `operands` (4 words a case), returning one
// word a case.
Vector<std::uint32_t> runBlendArithmetic(Backend backend,
                                         const Vector<std::uint32_t>& operands);

// One Canvas::blendShading per thread, for tests: (destination, source, alpha,
// coverage, mode) in, a pixel out.
struct ShadingArithmeticKernel final : BlendKernelBase
{
    static constexpr int operandWords = 5;

    ShadingArithmeticKernel();

    void define() override;

    GPU::Uniform<GPU::UIntInputBuffer> operands;
    GPU::Uniform<GPU::UIntOutputBuffer> results;
    GPU::Uniform<GPU::UInt> count;

    EACP_SHADER(operands, results, count)
};

// Runs ShadingArithmeticKernel over `operands` (5 words a case), returning one
// word a case.
Vector<std::uint32_t> runShadingArithmetic(Backend backend,
                                           const Vector<std::uint32_t>& operands);

// One layer pixel's landing per thread, for tests: (destination, source, alpha,
// coverage, mode, landsByLayerRule) in, a pixel out.
struct LayerArithmeticKernel final : BlendKernelBase
{
    static constexpr int operandWords = 6;

    LayerArithmeticKernel();

    void define() override;

    GPU::Uniform<GPU::UIntInputBuffer> operands;
    GPU::Uniform<GPU::UIntOutputBuffer> results;
    GPU::Uniform<GPU::UInt> count;

    EACP_SHADER(operands, results, count)
};

// Runs LayerArithmeticKernel over `operands` (6 words a case), returning one
// word a case.
Vector<std::uint32_t> runLayerArithmetic(Backend backend,
                                         const Vector<std::uint32_t>& operands);
} // namespace eacp::CanvasGPU
