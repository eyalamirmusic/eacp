#pragma once

#include "../Pipeline/ComputePipeline.h"
#include "ComputeKernel.h"
#include "ShaderProgram.h"

namespace eacp::GPU
{
class ComputePass;
class Device;

// A ComputeKernel plus the pipeline prepare() builds from it on a Device.
class ComputeProgram : public ComputeKernel
{
public:
    ComputeProgram();
    ~ComputeProgram() override;

    explicit ComputeProgram(ThreadGroupShape shape);

    // Prepare on the Device whose passes will dispatch the kernel.
    void prepare(Device& device);

    void prepare();

    // Refused values log and leave an invalid pipeline.
    void prepare(Device& device, const OverrideValues& overrides);
    void prepare(const OverrideValues& overrides);

    // Call after prepare(). Returns isValid().
    bool specialize(const OverrideValues& overrides);

    // An invalid Device fits.
    bool fitsThreadgroupMemory(const Device& device) const;

    // Whether the kernel's packed fragments build at all here; only Metal
    // refuses. Device::supportsHalfSimdMatrix answers "natively".
    bool fitsPackedSimdMatrix(const Device& device) const;

    bool fitsStorageTextures(const Device& device) const;

    bool fitsShaderFloat16(const Device& device) const;

    bool fitsRayQueries(const Device& device) const;

    // When true, the kernel traces only structures made on the fallback path.
    bool usesRayQueryFallback() const;

    const ComputePipeline& pipeline() const;

    // A dispatch of an invalid program does nothing. False before prepare().
    bool isValid() const;

    // False before prepare().
    bool isPrecompiled() const;

    bool isPrecompiled(const OverrideValues& overrides) const;

    void bindResources(ComputePass& pass);

private:
    void reportSimdWidthMismatch() const;

    void buildRefusedPipeline(Device& device);

    void reportUnsupportedPackedSimdMatrix(const Device& device) const;

    void reportUnsupportedStorageTexture(const Device& device) const;

    void reportUnsupportedShaderFloat16() const;

    void reportThreadgroupMemoryOverBudget(const Device& device) const;

    bool fitsDevice(Device& device) const;

    void useRefusedPipeline(Device& device);

    struct Specialization
    {
        Specialization(Device& device,
                       const ShaderLibrary& library,
                       const PipelineConstants& constantsToUse)
            : constants(constantsToUse)
            , pipeline(device, library, constantsToUse)
        {
        }

        PipelineConstants constants;
        ComputePipeline pipeline;
    };

    Device* preparedDevice = nullptr;
    bool refused = false;
    bool rayQueryFallback = false;

    const TopLevelAccelerationStructure* emptyScene = nullptr;
    std::shared_ptr<const ShaderLibrary> shaderLibrary;
    OwnedVector<Specialization> specializations;
    std::optional<ShaderLibrary> refusedLibrary;
    std::optional<ComputePipeline> refusedPipeline;
    const ComputePipeline* currentPipeline = nullptr;
};
} // namespace eacp::GPU
