#pragma once

#include "../Common.h"

#include "PassBinding.h"

#include "../Buffer/Buffer.h"
#include "../RayTracing/AccelerationStructure.h"
#include "../Shader/ShaderSource.h"
#include "../Texture/Texture.h"

namespace eacp::GPU
{
class ComputePipeline;
class Sampler;

// Counts threadgroups, not threads.
struct DispatchArguments
{
    std::uint32_t groupsX = 1;
    std::uint32_t groupsY = 1;
    std::uint32_t groupsZ = 1;
};

// Concurrent dispatches may overlap; ComputePass::barrier() orders them.
enum class DispatchOrder
{
    Serial,
    Concurrent
};

// Ends on destruction. An input and an output buffer must use distinct slots.
class ComputePass
{
public:
    explicit ComputePass(void* encoder, DispatchOrder order = DispatchOrder::Serial);
    ~ComputePass();

    ComputePass(const ComputePass&) = delete;
    ComputePass& operator=(const ComputePass&) = delete;

    // Counts calls as asked for, including dropped dispatches and no-op barriers.
    struct Recorded
    {
        bool operator==(const Recorded&) const = default;

        int pipelineSets = 0;
        int dispatches = 0;
        int indirectDispatches = 0;
        int barriers = 0;
    };

    const Recorded& recorded() const;

    void setPipeline(const ComputePipeline& pipeline);

    void setInputBuffer(const Buffer& buffer, int slot);
    void setOutputBuffer(const Buffer& buffer, int slot);

    // range.offset must be a multiple of Device::storageBufferOffsetAlignment().
    void setInputBuffer(const BufferRange& range, int slot);
    void setOutputBuffer(const BufferRange& range, int slot);

    // Takes the slot an input buffer would.
    void setAccelerationStructure(const TopLevelAccelerationStructure& structure,
                                  int slot);

    void setInputTexture(const Texture& texture,
                         int slot,
                         TextureSampling sampling = {});

    void setInputTexture(const Texture& texture, int slot, const Sampler& sampler);

    // `texture` needs TextureDescriptor::computeWrite, else it is not bound.
    void setOutputTexture(const Texture& texture, int slot);

    void setSampler(const Sampler& sampler, int slot);

    void setInputTextureLevel(const Texture& texture,
                              int slot,
                              int level,
                              TextureSampling sampling = {});
    void setOutputTextureLevel(const Texture& texture, int slot, int level);

    void setInputTextureAsArray(const Texture& texture,
                                int slot,
                                int level = 0,
                                TextureSampling sampling = {});
    void setOutputTextureAsArray(const Texture& texture, int slot, int level = 0);

    // The pass that drew `renderTarget`'s depth must have ended with
    // DepthAction::Keep.
    void setInputDepthTexture(const Texture& renderTarget,
                              int slot,
                              TextureSampling sampling = {});
    void setInputDepthTexture(const Texture& renderTarget,
                              int slot,
                              const Sampler& sampler);

    void setInputDepthTextureSlice(const Texture& renderTarget,
                                   int slice,
                                   int slot,
                                   TextureSampling sampling = {});
    void setInputDepthTextureSlice(const Texture& renderTarget,
                                   int slice,
                                   int slot,
                                   const Sampler& sampler);

    void setBytes(const void* data, std::int64_t bytes, int slot = 0);

    template <typename T>
    void setUniform(const T& value, int slot = 0)
    {
        setBytes(&value, (std::int64_t) sizeof(T), slot);
    }

    void dispatch(int count);
    void dispatch(int width, int height);
    void dispatch(int width, int height, int depth);

    // offsetInBytes is a multiple of four and leaves a whole DispatchArguments.
    void dispatchIndirect(const Buffer& arguments, std::int64_t offsetInBytes = 0);

    template <typename Program>
    void dispatch(Program& program, int count)
    {
        setPipeline(program.pipeline());
        program.bindResources(*this);

        const auto* uniforms = program.packedUniforms(count);
        setBytes(uniforms, program.uniformByteSize());
        dispatch(count);
    }

    template <typename Program>
    void dispatch(Program& program, int width, int height)
    {
        setPipeline(program.pipeline());
        program.bindResources(*this);

        const auto* uniforms = program.packedUniforms(width, height);
        setBytes(uniforms, program.uniformByteSize());
        dispatch(width, height);
    }

    template <typename Program>
    void dispatch(Program& program, int width, int height, int depth)
    {
        setPipeline(program.pipeline());
        program.bindResources(*this);

        const auto* uniforms = program.packedUniforms(width, height, depth);
        setBytes(uniforms, program.uniformByteSize());
        dispatch(width, height, depth);
    }

    // guardCount is the largest the GPU-decided count can be, usually the
    // output's capacity.
    template <typename Program>
    void dispatchIndirect(Program& program,
                          const Buffer& arguments,
                          int guardCount,
                          std::int64_t offsetInBytes = 0)
    {
        setPipeline(program.pipeline());
        program.bindResources(*this);

        const auto* uniforms = program.packedUniforms(guardCount);
        setBytes(uniforms, program.uniformByteSize());
        dispatchIndirect(arguments, offsetInBytes);
    }

    // A no-op in a Serial pass.
    void barrier();

    void end();

    // Metal buffer(uniformBase + slot) holds uniform block `slot`.
    static constexpr int uniformBase = 16;

    static constexpr int threadGroupWidth = 64;
    static constexpr int threadGroupSize2D = 8;
    static constexpr int threadGroupSize3D = 4;
    static constexpr int portableBufferSlots = 8;
    static constexpr int maxBufferSlots = uniformBase;

    // D3D t/u(textureRegisterBase + slot) holds texture `slot`.
    static constexpr int textureRegisterBase = portableBufferSlots;

private:
    void encodePipeline(const ComputePipeline& pipeline);
    void encodeDispatch(int count);
    void encodeDispatch(int width, int height);
    void encodeDispatch(int width, int height, int depth);
    void encodeDispatchIndirect(const Buffer& arguments, std::int64_t offsetInBytes);
    void encodeBarrier();

    // `slice` is read only for TexturePlane::DepthSlice.
    void bindNativeInputTexture(TexturePlane plane,
                                const Texture& texture,
                                int slice,
                                int slot,
                                const PassSampler& sampler);

    void setNativeAccelerationStructure(
        const TopLevelAccelerationStructure& structure, int slot);

    ThreadGroupShape groupFor1D() const;
    ThreadGroupShape groupFor2D() const;
    ThreadGroupShape groupFor3D() const;

    ThreadGroupShape boundGroup;

    bool boundPipeline = false;

    Recorded counts;

    struct Native;
    Pimpl<Native> impl;
};
} // namespace eacp::GPU
