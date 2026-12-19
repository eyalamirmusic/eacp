#pragma once

#include "../Common.h"

#include "../Shader/PipelineConstants.h"
#include "../Shader/ShaderSource.h"

namespace eacp::GPU
{
class Device;
class ShaderLibrary;

// Create via Device::makeComputePipeline.
class ComputePipeline
{
public:
    ComputePipeline(Device& device, const ShaderLibrary& library);

    // Constants left out keep the shader's defaults.
    ComputePipeline(Device& device,
                    const ShaderLibrary& library,
                    const PipelineConstants& constants);

    bool isValid() const;

    // Unset for a hand-written source that named none.
    constexpr ThreadGroupShape threadGroupShape() const { return groupShape; }

    // Metal's threadExecutionWidth; zero on the other backends.
    int threadExecutionWidth() const;

    void* nativeState() const;

private:
    ThreadGroupShape groupShape;

    struct Native;
    Pimpl<Native> impl;
};
} // namespace eacp::GPU
