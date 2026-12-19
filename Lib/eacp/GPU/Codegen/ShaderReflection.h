#pragma once

#include "../Shader/PipelineConstants.h"
#include "ShaderGraph.h"

#include <string_view>

namespace eacp::GPU
{
// A kernel's bindings are all the compute stage's; a render binding no stage
// reads has no stage.
struct StageVisibility
{
    bool includes(ShaderStage stage) const;
    bool isEmpty() const;

    bool operator==(const StageVisibility& other) const = default;

    bool vertex = false;
    bool fragment = false;
    bool compute = false;
};

enum class BindingKind : std::uint8_t
{
    UniformBlock,
    StorageBuffer,
    Texture,
    StorageTexture,
    Sampler,
    ComparisonSampler,

    // Bound with setAccelerationStructure at its storage-buffer slot.
    AccelerationStructure
};

std::string_view bindingKindName(BindingKind kind);

struct ShaderBinding
{
    // Textures and samplers share one slot counter; buffers use another.
    bool isTextureSlot() const;

    BindingKind kind = BindingKind::UniformBlock;

    int slot = 0;

    // Empty for the uniform block and a ShaderBuilder's own bindings.
    std::string name;

    StageVisibility stages;

    // StorageBuffer only; structType indexes ShaderReflection::structs.
    BufferAccess access = BufferAccess::Read;
    ValueType elementType = ValueType::Float;
    int structType = -1;

    // Texture and StorageTexture only.
    TextureKind textureKind = TextureKind::Texture2D;
    TextureSampling sampling;
    TextureFormat format = TextureFormat::RGBA32Float;
    TextureAccess textureAccess = TextureAccess::Sample;
};

// offset and size are in bytes, in UniformLayout.h's MSL layout.
struct UniformMember
{
    std::string name;
    ValueType type = ValueType::Float;
    int offset = 0;
    int size = 0;
    bool gridExtent = false;
};

struct VertexInputReflection
{
    int location = 0;
    ValueType type = ValueType::Float;
    StepRate stepRate = StepRate::PerVertex;
    int bufferIndex = 0;
};

// attribute is the vertex input's location where the fragment stage reads one
// directly, else -1.
struct VaryingReflection
{
    int location = 0;
    ValueType type = ValueType::Float;
    Interpolation interpolation;
    int attribute = -1;
};

struct OverrideReflection
{
    int id = 0;
    std::string name;
    ValueType type = ValueType::Float;
    bool hasDefault = false;

    PipelineConstant defaultValue;
};

struct FunctionParameterReflection
{
    ValueType type = ValueType::Float;
    int structType = -1;
};

// calledFrom is empty for a function no stage calls, which is not emitted.
struct FunctionReflection
{
    std::string name;
    Vector<FunctionParameterReflection> parameters;
    bool returnsValue = false;
    ValueType returnType = ValueType::Bool;
    int returnStruct = -1;
    StageVisibility calledFrom;
    bool calledAsStatement = false;
    bool writesStorage = false;
    bool discards = false;
    bool isPure = false;
};

// In WGSL's storage layout; size is also the stride in a buffer.
struct StructReflection
{
    std::string name;
    Vector<StructMember> members;
    int size = 0;
    int alignment = 1;
    bool hostShareable = true;
};

struct ShaderReflection
{
    // Null where there is none.
    const ShaderBinding* findBinding(BindingKind kind, int slot) const;
    const ShaderBinding* findBinding(std::string_view name) const;

    const OverrideReflection* findOverride(std::string_view name) const;
    const FunctionReflection* findFunction(std::string_view name) const;

    // Uniform block, then storage buffers, then texture slots, each by slot.
    Vector<ShaderBinding> bindings;

    Vector<UniformMember> uniformMembers;

    int uniformBlockSize = 0;

    Vector<VertexInputReflection> vertexInputs;
    Vector<VaryingReflection> varyings;
    Vector<OverrideReflection> overrides;
    Vector<FunctionReflection> functions;
    Vector<StructReflection> structs;

    bool isCompute = false;

    DispatchRank dispatchRank = DispatchRank::OneD;
    ThreadGroupShape workgroupSize;
    int threadgroupMemoryBytes = 0;

    bool usesHalf = false;
    bool usesSampleRateShading = false;
    bool usesRayQueries = false;
};

ShaderReflection reflectShader(const ShaderGraph& graph);
} // namespace eacp::GPU
