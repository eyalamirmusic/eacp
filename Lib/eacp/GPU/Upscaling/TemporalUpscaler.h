#pragma once

#include "TemporalJitter.h"

#include "../Texture/Texture.h"

#include <eacp/Core/Utils/Containers.h>

namespace eacp::GPU
{
class Device;
class Frame;
class TemporalUpscalerBackend;

// What a TemporalUpscaler takes in and gives out; fixed for its lifetime. The
// formats are those of the textures each encode() is handed. The compute
// fallback reads colour and motion as any float-sampled format, and writes
// output as RGBA16Float only.
struct TemporalUpscalerDescriptor
{
    int inputWidth = 0;
    int inputHeight = 0;
    int outputWidth = 0;
    int outputHeight = 0;

    TextureFormat colour = TextureFormat::RGBA16Float;
    TextureFormat motion = TextureFormat::RG16Float;
    TextureFormat output = TextureFormat::RGBA16Float;

    // Near depth is 1 and far is 0.
    bool reversedDepth = false;
};

// One frame's textures, at the descriptor's sizes:
// - colour: the jittered, input-sized scene colour, linear (HDR is fine),
//   already multiplied by preExposure. Sampled.
// - depth: the input-sized render target whose depth buffer is read, made with
//   TextureDescriptor::sampleableDepth and kept (DepthAction::Keep).
// - motion: input-sized, in input UV units, pointing from the current pixel to
//   where that surface was last frame, y down (unjittered), once multiplied by
//   motionScale. Sampled.
// - output: output-sized, made with TextureDescriptor::computeWrite. MetalFX
//   writes a render target, so on Apple it writes its own and copies it in
//   unless output is also a renderTarget.
// - jitter: this frame's projection jitter in input pixels, as temporalJitter
//   gives it (x right, y down).
// - motionScale: multiplies motion's values before use; {-1, -1} takes motion
//   that points from last frame to the current pixel.
// - preExposure: what colour was scaled by; the history is kept divided by it,
//   so a change of exposure does not ghost, and the output is scaled by it
//   again.
struct TemporalUpscaleInputs
{
    const Texture& colour;
    const Texture& depth;
    const Texture& motion;
    Texture& output;
    Maths::Vec2 jitter;
    Maths::Vec2 motionScale {1.f, 1.f};
    bool resetHistory = false;
    float preExposure = 1.f;
};

// Reconstructs an output-resolution image from jittered input-resolution frames
// and its own history: the platform's upscaler where
// Device::usesUpscalerFallback() is false, eacp's compute kernels otherwise.
class TemporalUpscaler
{
public:
    TemporalUpscaler(Device& device, const TemporalUpscalerDescriptor& descriptor);
    ~TemporalUpscaler();

    TemporalUpscaler(TemporalUpscaler&&) noexcept;
    TemporalUpscaler& operator=(TemporalUpscaler&&) noexcept;

    // Whether the platform's upscaler runs rather than the compute fallback.
    bool isNative() const;

    // False where neither path could be made; encode() then does nothing.
    bool isValid() const;

    const TemporalUpscalerDescriptor& getDescriptor() const;

    // Call with no pass open. Textures of the wrong size are logged and skipped.
    void encode(Frame& frame, const TemporalUpscaleInputs& inputs);

    // The next encode() starts from the current frame alone.
    void resetHistory();

private:
    TemporalUpscalerDescriptor descriptor;
    OwningPointer<TemporalUpscalerBackend> backend;
};
} // namespace eacp::GPU
