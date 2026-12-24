#pragma once

#include "BlendKernels.h"

#include <functional>

namespace eacp::CanvasGPU
{
// Zeroes words [firstPixel, pixelCount) of a layer's pixels.
struct ClearKernel final : GPU::ComputeProgram
{
    ClearKernel();

    void define() override;

    GPU::Uniform<GPU::UIntOutputBuffer> target;
    GPU::Uniform<GPU::UInt> firstPixel;
    GPU::Uniform<GPU::UInt> pixelCount;

    EACP_SHADER(target, firstPixel, pixelCount)
};

// A transparency layer's landing, one thread per pixel of a rectangle of the canvas
// (rows from the top). Pixel (x, y) of the canvas is word base + y * width + x,
// wrapping at 2^32, of the layer's pixels, of the target's and, with `clipped`, of
// the clip.
struct LandingKernelBase : BlendKernelBase
{
    GPU::Uniform<GPU::UIntInputBuffer> layer;
    GPU::Uniform<GPU::UIntInputBuffer> clip;
    GPU::Uniform<GPU::UIntOutputBuffer> target;

    GPU::Uniform<GPU::UInt> firstPixel;
    GPU::Uniform<GPU::UInt> pixelCount;
    GPU::Uniform<GPU::UInt> rectLeft;
    GPU::Uniform<GPU::UInt> rectTop;
    GPU::Uniform<GPU::UInt> rectWidth;
    GPU::Uniform<GPU::UInt> layerBase;
    GPU::Uniform<GPU::UInt> layerWidth;
    GPU::Uniform<GPU::UInt> clipped;
    GPU::Uniform<GPU::UInt> clipBase;
    GPU::Uniform<GPU::UInt> clipWidth;
    GPU::Uniform<GPU::UInt> targetBase;
    GPU::Uniform<GPU::UInt> targetWidth;
    GPU::Uniform<GPU::UInt> alpha;
    GPU::Uniform<GPU::UInt> blend;
    GPU::Uniform<GPU::UInt> byLayerRule;

    EACP_SHADER(layer,
                clip,
                target,
                firstPixel,
                pixelCount,
                rectLeft,
                rectTop,
                rectWidth,
                layerBase,
                layerWidth,
                clipped,
                clipBase,
                clipWidth,
                targetBase,
                targetWidth,
                alpha,
                blend,
                byLayerRule)

protected:
    void definePixel(const std::function<GPU::UInt(const Pixels& pixels)>& land);
};

// The basic blends (isBasicBlend).
struct LandingKernel final : LandingKernelBase
{
    LandingKernel();

    void define() override;
};

// Every other blend.
struct AdvancedLandingKernel final : LandingKernelBase
{
    AdvancedLandingKernel();

    void define() override;
};
} // namespace eacp::CanvasGPU
