#pragma once

#include "../Codegen/ComputeProgram.h"

// The compute fallback of TemporalUpscaler.
namespace eacp::GPU::TemporalUpscale
{
// One thread per output pixel: rebuilds the pixel from the jittered input
// samples around it, weighted by how close each landed in output pixels,
// reprojects the history along the closest surface's motion, clips it to the
// samples' colour box and blends the two by the weight each has gathered (the
// history's in its alpha).
struct Resolve final : ComputeProgram
{
    Resolve();

    void define() override;

    Uniform<Texture2D> colour;
    Uniform<TextureDepth2D> depth;
    Uniform<Texture2D> motion;
    Uniform<Texture2D> history;
    Uniform<StorageTexture2D<TextureFormat::RGBA16Float>> output;
    Uniform<StorageTexture2D<TextureFormat::RGBA16Float>> nextHistory;
    Uniform<Float2> inputSize;
    Uniform<Float2> outputSize;
    Uniform<Float2> jitter;
    Uniform<Float2> motionScale;
    Uniform<Float> preExposure;
    Uniform<Float> historyWeight;
    Uniform<Float> depthSign;

    EACP_SHADER(colour,
                depth,
                motion,
                history,
                output,
                nextHistory,
                inputSize,
                outputSize,
                jitter,
                motionScale,
                preExposure,
                historyWeight,
                depthSign)
};

// Prepared once per Device (Device::perDevice).
struct Kernels
{
    void prepareOnce(Device& device);
    bool isValid() const;

    Resolve resolve;

    bool prepared = false;
};
} // namespace eacp::GPU::TemporalUpscale
