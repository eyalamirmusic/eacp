#pragma once

#include "../Texture/Texture.h"

namespace eacp::GPU
{
class Sampler;

enum class TexturePlane
{
    Color,
    Depth,
    DepthSlice
};

// The Sampler a texture is bound with, else the shader's compiled-in sampling.
struct PassSampler
{
    // The Sampler's handle, else the shared Device's for `sampling`.
    void* native() const;

    TextureSampling sampling {};
    const Sampler* sampler = nullptr;
};
} // namespace eacp::GPU
