#pragma once

#include "../Shader/ShaderSource.h"
#include "GeneratedShader.h"
#include "OverrideValues.h"
#include "RayQuery.h"
#include "Samplers.h"
#include "ShaderFunction.h"
#include "ShaderGraph.h"
#include "ShaderStruct.h"
#include "ShaderValue.h"
#include "StorageTextures.h"
#include "TextureFunctions.h"

#include <concepts>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <type_traits>
#include <utility>

namespace eacp::GPU
{
namespace detail
{
ShaderBackend nativeShaderBackend();

template <typename T>
struct OverrideDefault;

template <>
struct OverrideDefault<Float>
{
    using type = float;
    static PipelineConstant encode(float value)
    {
        return PipelineConstant::ofFloat(0, value);
    }
};

template <>
struct OverrideDefault<Half>
{
    using type = float;
    static PipelineConstant encode(float value)
    {
        return PipelineConstant::ofHalf(0, value);
    }
};

template <>
struct OverrideDefault<Int>
{
    using type = int;
    static PipelineConstant encode(int value)
    {
        return PipelineConstant::ofInt(0, value);
    }
};

template <>
struct OverrideDefault<UInt>
{
    using type = unsigned;
    static PipelineConstant encode(unsigned value)
    {
        return PipelineConstant::ofUInt(0, value);
    }
};

template <>
struct OverrideDefault<Bool>
{
    using type = bool;
    static PipelineConstant encode(bool value)
    {
        return PipelineConstant::ofBool(0, value);
    }
};

// Variables made while one is alive have module scope.
struct ModuleScope
{
    explicit ModuleScope(ShaderGraph& graphToUse)
        : graph(graphToUse)
    {
        graph.beginModuleScope();
    }

    ~ModuleScope() { graph.endModuleScope(); }

    ModuleScope(const ModuleScope&) = delete;
    ModuleScope& operator=(const ModuleScope&) = delete;

    ShaderGraph& graph;
};
} // namespace detail

template <typename T>
concept OverridableHandle = requires { typename detail::OverrideDefault<T>::type; };

// A Float to Float4, an Int to Int4 or a UInt to UInt4, or a Uniform<> of one.
template <typename T>
concept FragmentOutputValue =
    ShaderHandleLike<T> && isFragmentOutputType(ValueTypeOf<ShaderHandle<T>>::value);

// ShaderBuilder::build() for `backend`. A ray-tracing graph carries its compute
// fallback (rayQueryFallback); on WebGPU it is the fallback alone.
GeneratedShader buildShader(const ShaderGraph& graph, ShaderBackend backend);

// Without the ray-query fallback.
GeneratedShader buildShaderAsIs(const ShaderGraph& graph, ShaderBackend backend);

// Made by caseOf and defaultCase; recorded when switchOn runs.
template <typename Body>
struct SwitchClause
{
    SwitchClause(CaseLabels labelsToUse, Body bodyToUse)
        : labels(std::move(labelsToUse))
        , body(std::move(bodyToUse))
    {
    }

    template <typename Other>
        requires(!std::same_as<Other, Body>
                 && std::constructible_from<Body, const Other&>)
    SwitchClause(const SwitchClause<Other>& other)
        : labels(other.labels)
        , body(other.body)
    {
    }

    CaseLabels labels;
    Body body;
};

// For clauses known only while the shader is being built.
using SwitchCase = SwitchClause<std::function<void()>>;
using SwitchCases = Vector<SwitchCase>;

template <typename Body>
SwitchClause<std::decay_t<Body>> caseOf(std::int64_t value, Body&& body)
{
    return {{{value}, false}, std::forward<Body>(body)};
}

template <typename Body>
SwitchClause<std::decay_t<Body>> caseOf(std::initializer_list<std::int64_t> values,
                                        Body&& body)
{
    return {{Vector<std::int64_t>(values), false}, std::forward<Body>(body)};
}

template <typename Body>
SwitchClause<std::decay_t<Body>> caseOf(const Vector<std::int64_t>& values,
                                        Body&& body)
{
    return {{values, false}, std::forward<Body>(body)};
}

template <typename Body>
SwitchClause<std::decay_t<Body>> defaultCase(Body&& body)
{
    return {{{}, true}, std::forward<Body>(body)};
}

class ShaderBuilder
{
public:
    template <typename T>
    T vertexInput()
    {
        static_assert(!isHalf(ValueTypeOf<T>::value),
                      "eacp: a vertex attribute is no f16 - declare it Float and "
                      "convert with toHalf().");

        auto value = T {};
        value.graph = &graphData;
        value.node = graphData.addInput(ValueTypeOf<T>::value);
        return value;
    }

    // Read from the per-instance vertex buffer at slot 1, or at bufferIndex.
    // Inputs sharing a slot share its step rate.
    template <typename T>
    T instanceInput()
    {
        static_assert(!isHalf(ValueTypeOf<T>::value),
                      "eacp: a vertex attribute is no f16 - declare it Float and "
                      "convert with toHalf().");

        auto value = T {};
        value.graph = &graphData;
        value.node = graphData.addInstanceInput(ValueTypeOf<T>::value);
        return value;
    }

    template <typename T>
    T instanceInput(int bufferIndex)
    {
        static_assert(!isHalf(ValueTypeOf<T>::value),
                      "eacp: a vertex attribute is no f16 - declare it Float and "
                      "convert with toHalf().");

        auto value = T {};
        value.graph = &graphData;
        value.node = graphData.addInstanceInput(ValueTypeOf<T>::value, bufferIndex);
        return value;
    }

    // Perspective-correct at the pixel centre; flat for an Int or UInt.
    template <typename T>
    T varying(const T& vertexValue)
    {
        return varying(vertexValue, defaultInterpolation(ValueTypeOf<T>::value));
    }

    // An Int or UInt varying takes only flat. Sample sampling needs
    // Device::supportsSampleRateShading on Vulkan.
    template <typename T>
    T varying(const T& vertexValue, const Interpolation& interpolation)
    {
        static_assert(!isBoolean(ValueTypeOf<T>::value),
                      "Bool cannot be a varying: GLSL allows no boolean stage "
                      "input or output. Carry an Int and test it, or compare in "
                      "the fragment stage.");

        static_assert(!isHalf(ValueTypeOf<T>::value),
                      "eacp: a varying is no f16 - a 16-bit stage input or output "
                      "needs Vulkan's storageInputOutput16, which most devices "
                      "lack. Carry a Float and convert with toHalf().");

        auto value = T {};
        value.graph = &graphData;
        value.node = graphData.addVarying(
            ValueTypeOf<T>::value, vertexValue.node, interpolation);
        return value;
    }

    // Any value type but Bool and the boolean vectors: send a flag as a float.
    template <typename T>
    T uniform()
    {
        static_assert(!isBoolean(ValueTypeOf<T>::value),
                      "Bool cannot be a uniform: MSL packs it into one byte and "
                      "an HLSL cbuffer into four. Send a Float and compare it.");

        static_assert(!isHalf(ValueTypeOf<T>::value),
                      "eacp: an f16 cannot be a uniform: the block packs at four "
                      "bytes a component, HLSL holds no 16-bit constant below SM "
                      "6.2 and std140 needs uniformAndStorageBuffer16BitAccess. "
                      "Send a Float and convert with toHalf().");

        auto value = T {};
        value.graph = &graphData;
        value.node = graphData.addUniform(ValueTypeOf<T>::value);
        return value;
    }

    // Bind the GPU::Texture at the returned handle's slot.
    Texture2D texture(TextureSampling sampling = {});

    // Sampled with a Float3 direction; bind a texture made with
    // TextureDescriptor::cube.
    TextureCube cubeTexture(TextureSampling sampling = {});

    // Bound with RenderPass::setFragmentDepthTexture to a target made with
    // TextureDescriptor::sampleableDepth, after the pass that kept its depth.
    TextureDepth2D depthTexture(TextureSampling sampling = {});

    // Sampling with TextureCompare::LessEqual makes a depth form a shadow map,
    // read with sampleCompare().
    Texture2DArray textureArray(TextureSampling sampling = {});
    TextureDepth2DArray depthTextureArray(TextureSampling sampling = {});

    // Depth forms are bound with RenderPass::setFragmentDepthTexture.
    Texture3D texture3D(TextureSampling sampling = {});
    TextureCubeArray cubeTextureArray(TextureSampling sampling = {});
    TextureDepthCube depthCubeTexture(TextureSampling sampling = {});
    TextureDepthCubeArray depthCubeTextureArray(TextureSampling sampling = {});

    detail::TextureHandle textureOfKind(TextureKind kind,
                                        TextureSampling sampling = {});

    template <typename Handle>
    Handle storageTexture()
    {
        auto handle = Handle {};
        static_cast<detail::TextureHandle&>(handle) =
            storageTextureOf(Handle::layout);
        return handle;
    }

    detail::TextureHandle storageTextureOf(const StorageTextureLayout& layout);

    SamplerBinding sampler();
    ComparisonSamplerBinding comparisonSampler();
    detail::SamplerHandle samplerOf(bool comparison);

    // x and y in pixels from the top left, y down, at pixel centres (.5); z the
    // depth, w 1 / clip w. Fragment stage only.
    Float4 fragmentCoordinate();

    // Vertex stage only; pass one to the fragment stage with varying().
    UInt vertexId();
    UInt instanceId();

    // By RenderPipelineDescriptor::frontFace. Fragment stage only.
    Bool frontFacing();

    // Fragment stage only. Reading it shades once per sample; on Vulkan that
    // needs sampleRateShading.
    UInt sampleIndex();

    // The rasterizer's coverage, one bit per sample. Fragment stage only.
    UInt sampleMask();

    // Needs a depth attachment and costs the early depth test; the target
    // clamps the value to 0..1.
    void fragmentDepth(const Float& depth);

    // ANDed with the rasterizer's coverage. Multisampled targets only.
    void fragmentSampleMask(const UInt& mask);

    UInt threadId();

    // Makes the kernel 2D: dispatch it with ComputePass::dispatch(width, height).
    ThreadPosition threadPosition();

    // Makes the kernel 3D: dispatch it with ComputePass::dispatch(w, h, depth).
    ThreadPosition3 threadPosition3();

    // Fixes the rank as threadPosition() and threadPosition3() do.
    UInt2 threadId2();
    UInt3 threadId3();

    // Each fixes the dispatch rank as the global ids do.
    UInt localId();

    ThreadPosition localPosition();

    ThreadPosition3 localPosition3();

    UInt groupId();

    ThreadPosition groupPosition();

    ThreadPosition3 groupPosition3();

    UInt2 localId2();
    UInt3 localId3();
    UInt2 groupId2();
    UInt3 groupId3();

    // The bound the dispatch supplied; a kernel that barriers bounds its own
    // stores with it.
    UInt gridCount();

    UInt gridWidth();

    UInt gridHeight();

    // 3D kernels only.
    UInt gridDepth();

    // x + y * width + z * width * height of the local position.
    UInt localIndex();

    // 1 on axes the kernel's rank lacks. On D3D, an indirect dispatch gives the
    // groups its grid count covers, not the groups its arguments ran.
    UInt3 groupCount();

    // The hardware's on Metal; elsewhere localIndex() % simdGroupWidth and
    // simdGroupWidth.
    UInt simdLaneIndex();
    UInt simdGroupSize();

    // Left unset, the stock shape for the kernel's rank.
    void setThreadGroupShape(ThreadGroupShape shape);

    ThreadGroupShape threadGroupShape() const;

    // Size it against threadGroupShape().
    template <typename T>
    Shared<T> shared(int count)
    {
        return {&graphData, graphData.addSharedArray(ValueTypeOf<T>::value, count)};
    }

    // Uninitialised: write the elements and barrier() before counting.
    template <typename T>
    SharedAtomic<T> sharedAtomic(int count)
    {
        return {&graphData,
                graphData.addSharedArray(ValueTypeOf<T>::value, count, true)};
    }

    // Removes the kernel's bounds guard: bound stores with
    // ifThen(id < gridCount(), ...). Every thread of the group must reach it.
    void barrier(BarrierMemory memory = BarrierMemory::Workgroup);

    // Orders storage-buffer writes within the group only.
    void storageBarrier();

    // A barrier: every thread must reach it, with the same index. The result
    // is uniform, so it can steer a branch or loop around a barrier.
    template <typename T>
    T workgroupUniformLoad(const Shared<T>& shared, const UInt& index)
    {
        return loadUniformly<T>(shared.slot, index.node);
    }

    template <typename T>
    T workgroupUniformLoad(const Shared<T>& shared, unsigned index)
    {
        return loadUniformly<T>(shared.slot, graphData.addUIntConstant(index));
    }

    // A barrier: every thread of the group must reach it.
    Float groupSum(const Float& value);
    Float groupMax(const Float& value);
    Float groupMin(const Float& value);

    UInt groupSum(const UInt& value);
    UInt groupMax(const UInt& value);
    UInt groupMin(const UInt& value);

    // Folds per SIMD group. Every thread of the threadgroup must reach it with
    // the same branches taken. On Metal the hardware SIMD width must equal
    // simdWidth (ComputeProgram::prepare checks).
    Float simdSum(const Float& value);
    Float simdMax(const Float& value);
    Float simdMin(const Float& value);

    UInt simdSum(const UInt& value);
    UInt simdMax(const UInt& value);
    UInt simdMin(const UInt& value);

    // 0 to n - 1 in a group of simdGroupWidth * n threads.
    UInt simdGroupIndex();

    // Element (r, c) is at offset + r * rowStride + c; the whole 8x8 patch must
    // be in bounds. Every SIMD-group thread passes the same offset and stride.
    SimdMatrix simdMatrix(float fill = 0.f);

    SimdMatrix simdMatrix(const Shared<Float>& tile,
                          const UInt& offset,
                          const UInt& rowStride);

    SimdMatrix simdMatrix(const InputBuffer& buffer,
                          const UInt& offset,
                          const UInt& rowStride);

    SimdMatrix simdMatrix(const OutputBuffer& buffer,
                          const UInt& offset,
                          const UInt& rowStride);

    // Offset and row stride count 16-bit elements. The result is only an
    // operand of multiplyAccumulate. Fast only where
    // Device::supportsHalfSimdMatrix / supportsBFloat16SimdMatrix say so.
    SimdMatrix simdMatrixHalf(const InputBuffer& buffer,
                              const UInt& offset,
                              const UInt& rowStride);

    SimdMatrix simdMatrixBFloat16(const InputBuffer& buffer,
                                  const UInt& offset,
                                  const UInt& rowStride);

    // accumulator += left * right.
    void multiplyAccumulate(const SimdMatrix& accumulator,
                            const SimdMatrix& left,
                            const SimdMatrix& right);

    // Addressed as simdMatrix() loads.
    void write(const OutputBuffer& buffer,
               const UInt& offset,
               const UInt& rowStride,
               const SimdMatrix& value);

    void write(const Shared<Float>& tile,
               const UInt& offset,
               const UInt& rowStride,
               const SimdMatrix& value);

    InputBuffer inputBuffer();

    OutputBuffer outputBuffer();

    UIntInputBuffer uintInputBuffer();

    UIntOutputBuffer uintOutputBuffer();

    IntInputBuffer intInputBuffer();

    IntOutputBuffer intOutputBuffer();

    HalfInputBuffer halfInputBuffer();

    HalfOutputBuffer halfOutputBuffer();

    // Takes the next storage-buffer slot.
    AccelerationStructure accelerationStructure();

    template <ShaderStructLike T>
    StructInputBuffer<T> structInputBuffer()
    {
        auto buffer = StructInputBuffer<T> {};
        static_cast<detail::StructBufferHandle&>(buffer) =
            structBuffer(BufferAccess::Read, detail::declareStruct<T>);
        return buffer;
    }

    template <ShaderStructLike T>
    StructOutputBuffer<T> structOutputBuffer()
    {
        auto buffer = StructOutputBuffer<T> {};
        static_cast<detail::StructBufferHandle&>(buffer) =
            structBuffer(BufferAccess::Write, detail::declareStruct<T>);
        return buffer;
    }

    detail::StructBufferHandle structBuffer(BufferAccess access,
                                            int (*declare)(ShaderGraph&));

    template <ShaderStructLike T>
    T structZero()
    {
        return detail::structZero<T>(graphData);
    }

    // Every field is evaluated before any is stored.
    template <ShaderStructLike T>
    void
        write(const StructOutputBuffer<T>& buffer, const UInt& index, const T& value)
    {
        graphData.addMemberStore(
            buffer.slot,
            index.node,
            -1,
            detail::structValueNode(
                graphData, graphData.storageStructType(buffer.slot), value));
    }

    template <ShaderStructLike T>
    void write(const StructOutputBuffer<T>& buffer, unsigned index, const T& value)
    {
        write(buffer, buffer.index(index), value);
    }

    template <ShaderStructLike T, typename M>
    void write(const StructOutputBuffer<T>& buffer,
               const UInt& index,
               M T::* member,
               const M& value)
    {
        auto structId = graphData.storageStructType(buffer.slot);
        auto field = detail::structFieldOf(member);
        graphData.addMemberStore(
            buffer.slot,
            index.node,
            field,
            detail::structMemberNode<T>(graphData, structId, field, value));
    }

    // Bound as an output buffer is.
    AtomicBuffer atomicBuffer();

    // atomicMax and atomicMin compare as signed.
    IntAtomicBuffer intAtomicBuffer();

    // Yields the element's value from before. Relaxed ordering: order other
    // memory with a barrier.
    template <AtomicStorage Target>
    AtomicValue<Target> atomicAdd(const Target& target,
                                  const AtomicIndex& index,
                                  const AtomicOperand<AtomicValue<Target>>& value)
    {
        return atomic(AtomicOperation::Add, target, index, value);
    }

    // Each yields the element's value from before.
    template <AtomicStorage Target>
    AtomicValue<Target> atomicSub(const Target& target,
                                  const AtomicIndex& index,
                                  const AtomicOperand<AtomicValue<Target>>& value)
    {
        return atomic(AtomicOperation::Sub, target, index, value);
    }

    template <AtomicStorage Target>
    AtomicValue<Target> atomicMax(const Target& target,
                                  const AtomicIndex& index,
                                  const AtomicOperand<AtomicValue<Target>>& value)
    {
        return atomic(AtomicOperation::Max, target, index, value);
    }

    template <AtomicStorage Target>
    AtomicValue<Target> atomicMin(const Target& target,
                                  const AtomicIndex& index,
                                  const AtomicOperand<AtomicValue<Target>>& value)
    {
        return atomic(AtomicOperation::Min, target, index, value);
    }

    template <AtomicStorage Target>
    AtomicValue<Target> atomicAnd(const Target& target,
                                  const AtomicIndex& index,
                                  const AtomicOperand<AtomicValue<Target>>& value)
    {
        return atomic(AtomicOperation::And, target, index, value);
    }

    template <AtomicStorage Target>
    AtomicValue<Target> atomicOr(const Target& target,
                                 const AtomicIndex& index,
                                 const AtomicOperand<AtomicValue<Target>>& value)
    {
        return atomic(AtomicOperation::Or, target, index, value);
    }

    template <AtomicStorage Target>
    AtomicValue<Target> atomicXor(const Target& target,
                                  const AtomicIndex& index,
                                  const AtomicOperand<AtomicValue<Target>>& value)
    {
        return atomic(AtomicOperation::Xor, target, index, value);
    }

    template <AtomicStorage Target>
    AtomicValue<Target>
        atomicExchange(const Target& target,
                       const AtomicIndex& index,
                       const AtomicOperand<AtomicValue<Target>>& value)
    {
        return atomic(AtomicOperation::Exchange, target, index, value);
    }

    // Weak: it may fail when the two are equal, so retry on `exchanged`.
    template <AtomicStorage Target>
    CompareExchangeResult<AtomicValue<Target>>
        atomicCompareExchangeWeak(const Target& target,
                                  const AtomicIndex& index,
                                  const AtomicOperand<AtomicValue<Target>>& compare,
                                  const AtomicOperand<AtomicValue<Target>>& value)
    {
        auto at = index.nodeOn(graphData);
        auto comparand = compare.nodeOn(graphData);
        auto variables = graphData.addAtomic(AtomicOperation::CompareExchange,
                                             detail::atomicMemoryOf(target),
                                             target.slot,
                                             at,
                                             value.nodeOn(graphData),
                                             comparand);

        return {indexValue<AtomicValue<Target>>(
                    graphData.addVarRead(variables.previous)),
                indexValue<Bool>(graphData.addVarRead(variables.exchanged))};
    }

    WritableTexture2D writableTexture();

    void write(const OutputBuffer& buffer, const UInt& index, const Float& value);

    // N floats at index * N, as InputBuffer::read2/3/4 reads them, in N stores.
    void write(const OutputBuffer& buffer, const UInt& index, const Float2& value);

    void write(const OutputBuffer& buffer, const UInt& index, const Float3& value);

    void write(const OutputBuffer& buffer, const UInt& index, const Float4& value);

    // The same record in one store. Four-byte alignment, as read4's.
    void write2(const OutputBuffer& buffer, const UInt& index, const Float2& value);

    void write3(const OutputBuffer& buffer, const UInt& index, const Float3& value);

    void write4(const OutputBuffer& buffer, const UInt& index, const Float4& value);

    // Two fp16 values in one float slot, as InputBuffer::readHalf2 reads them.
    void writeHalf2(const OutputBuffer& buffer,
                    const UInt& index,
                    const Float2& value);

    void writeBFloat16x2(const OutputBuffer& buffer,
                         const UInt& index,
                         const Float2& value);

    // Four 8-bit integers in one float slot; the caller rounds.
    void writeInt8x4(const OutputBuffer& buffer,
                     const UInt& index,
                     const Int4& value);

    void writeUInt8x4(const OutputBuffer& buffer,
                      const UInt& index,
                      const UInt4& value);

    // Indexed as the matching read: readHalf4(i) reads writeHalf4(out, i, v).
    void writeHalf4(const OutputBuffer& buffer,
                    const UInt& index,
                    const Float4& value);

    void writeBFloat16x4(const OutputBuffer& buffer,
                         const UInt& index,
                         const Float4& value);

    // The caller rounds, as for writeInt8x4.
    void writeInt8x8(const OutputBuffer& buffer,
                     const UInt& index,
                     const Int4& low,
                     const Int4& high);

    void writeUInt8x8(const OutputBuffer& buffer,
                      const UInt& index,
                      const UInt4& low,
                      const UInt4& high);

    void writeInt8x16(const OutputBuffer& buffer,
                      const UInt& index,
                      const Int4& a,
                      const Int4& b,
                      const Int4& c,
                      const Int4& d);

    void writeUInt8x16(const OutputBuffer& buffer,
                       const UInt& index,
                       const UInt4& a,
                       const UInt4& b,
                       const UInt4& c,
                       const UInt4& d);

    void write(const UIntOutputBuffer& buffer, const UInt& index, const UInt& value);

    void write(const UIntOutputBuffer& buffer, const UInt& index, unsigned value);

    void write(const UIntOutputBuffer& buffer, unsigned index, const UInt& value);

    void write(const UIntOutputBuffer& buffer, unsigned index, unsigned value);

    // N integers at index * N, as UIntInputBuffer::read2/3/4 reads them.
    void
        write(const UIntOutputBuffer& buffer, const UInt& index, const UInt2& value);

    void
        write(const UIntOutputBuffer& buffer, const UInt& index, const UInt3& value);

    void
        write(const UIntOutputBuffer& buffer, const UInt& index, const UInt4& value);

    // The same records in one store, at four-byte alignment.
    void write2(const UIntOutputBuffer& buffer,
                const UInt& index,
                const UInt2& value);

    void write3(const UIntOutputBuffer& buffer,
                const UInt& index,
                const UInt3& value);

    void write4(const UIntOutputBuffer& buffer,
                const UInt& index,
                const UInt4& value);

    void write(const IntOutputBuffer& buffer, const UInt& index, const Int& value);

    void write(const IntOutputBuffer& buffer, const UInt& index, int value);

    void write(const IntOutputBuffer& buffer, unsigned index, const Int& value);

    void write(const IntOutputBuffer& buffer, unsigned index, int value);

    void write(const IntOutputBuffer& buffer, const UInt& index, const Int2& value);

    void write(const IntOutputBuffer& buffer, const UInt& index, const Int3& value);

    void write(const IntOutputBuffer& buffer, const UInt& index, const Int4& value);

    void write2(const IntOutputBuffer& buffer, const UInt& index, const Int2& value);

    void write3(const IntOutputBuffer& buffer, const UInt& index, const Int3& value);

    void write4(const IntOutputBuffer& buffer, const UInt& index, const Int4& value);

    // The index counts halves, or records for write2/3/4. A literal is rounded
    // to the nearest half.
    void write(const HalfOutputBuffer& buffer, const UInt& index, const Half& value);

    void write(const HalfOutputBuffer& buffer, const UInt& index, float value);

    void write(const HalfOutputBuffer& buffer, unsigned index, const Half& value);

    void
        write(const HalfOutputBuffer& buffer, const UInt& index, const Half2& value);

    void
        write(const HalfOutputBuffer& buffer, const UInt& index, const Half3& value);

    void
        write(const HalfOutputBuffer& buffer, const UInt& index, const Half4& value);

    template <AtomicStorage Target>
    void write(const Target& target,
               const AtomicIndex& index,
               const AtomicOperand<AtomicValue<Target>>& value)
    {
        auto at = index.nodeOn(graphData);
        auto stored = value.nodeOn(graphData);

        if (detail::atomicMemoryOf(target) == MemorySpace::Buffer)
            graphData.addStore(target.slot, at, stored);
        else
            graphData.addSharedStore(target.slot, at, stored);
    }

    template <typename T>
    void write(const Shared<T>& array, const UInt& index, const T& value)
    {
        graphData.addSharedStore(array.slot, index.node, value.node);
    }

    void write(const WritableTexture2D& texture,
               const UInt& x,
               const UInt& y,
               const Float4& color);

    template <TextureFormat Format, StorageAccess Access>
        requires(canStore(Access))
    void write(const StorageTexture2D<Format, Access>& texture,
               const TexelCoordinates2& coordinates,
               const StorageTexelOf<Format>& value)
    {
        detail::storeStorageTexel(texture, coordinates.node, -1, value.node);
    }

    template <TextureFormat Format, StorageAccess Access>
        requires(canStore(Access))
    void write(const StorageTexture2DArray<Format, Access>& texture,
               const TexelCoordinates2& coordinates,
               const TextureIndex& layer,
               const StorageTexelOf<Format>& value)
    {
        detail::storeStorageTexel(
            texture, coordinates.node, layer.nodeOn(graphData), value.node);
    }

    template <TextureFormat Format, StorageAccess Access>
        requires(canStore(Access))
    void write(const StorageTexture3D<Format, Access>& texture,
               const TexelCoordinates3& coordinates,
               const StorageTexelOf<Format>& value)
    {
        detail::storeStorageTexel(texture, coordinates.node, -1, value.node);
    }

    detail::ValueHandle addVertexInput(ValueType type);

    detail::ValueHandle addInstanceInput(ValueType type, int bufferIndex);

    detail::ValueHandle addUniform(ValueType type);

    Float constant(float value);

    // Rounded to the nearest half.
    Half halfConstant(float value);

    Bool boolean(bool value);

    Int integer(int value);

    UInt unsignedInteger(unsigned value);

    // Its value is given at prepare() (OverrideValues.h), required unless a
    // default is. Not usable as a workgroup size or array length.
    template <OverridableHandle T>
    T overrideConstant(const std::string& name)
    {
        auto result = T {};
        result.graph = &graphData;
        result.node = graphData.addOverride(name, ValueTypeOf<T>::value);
        return result;
    }

    template <OverridableHandle T>
    T overrideConstant(const std::string& name,
                       typename detail::OverrideDefault<T>::type defaultValue)
    {
        auto result = T {};
        result.graph = &graphData;
        result.node = graphData.addOverride(
            name,
            ValueTypeOf<T>::value,
            detail::OverrideDefault<T>::encode(defaultValue).bits);
        return result;
    }

    // Elements are evaluated once at the top of the body, so none may be a Var.
    template <ShaderHandleLike T, SameShaderHandle<T>... Rest>
    ConstantArray<ShaderHandle<T>, 1 + (int) sizeof...(Rest)>
        array(const T& first, const Rest&... rest)
    {
        auto elements = Vector<int> {};
        elements.add(ShaderHandle<T>(first).node);
        (elements.add(ShaderHandle<T>(rest).node), ...);

        return {&graphData,
                graphData.addArray(ValueTypeOf<ShaderHandle<T>>::value,
                                   std::move(elements))};
    }

    // Belongs to the stage open when it is made; a vertex one reaches the
    // fragment stage only through varying().
    template <ShaderHandleLike T>
    Var<ShaderHandle<T>> var(const T& initialValue)
    {
        return {graphData,
                ValueTypeOf<ShaderHandle<T>>::value,
                ShaderHandle<T>(initialValue).node};
    }

    Var<Float> var(float initialValue);

    Var<Bool> var(bool initialValue);

    Var<Int> var(int initialValue);

    Var<UInt> var(unsigned initialValue);

    template <typename T>
        requires(isMatrix(ValueTypeOf<T>::value))
    Var<T> var(const T& initialValue)
    {
        return {graphData, ValueTypeOf<T>::value, initialValue.node};
    }

    // Zero-filled, or holding the values given. In the stage open when made.
    template <typename T, int Size>
    PrivateArray<T, Size> privateArray()
    {
        if constexpr (ShaderStructLike<T>)
        {
            auto structId = detail::declareStruct<T>(graphData);
            return {graphData,
                    structId,
                    graphData.addStructArrayVariable(
                        structId, Size, graphData.addStructZero(structId))};
        }
        else
        {
            auto type = ValueTypeOf<T>::value;
            return {graphData,
                    graphData.addArrayVariable(type, Size, graphData.addZero(type))};
        }
    }

    template <ShaderStructLike T>
    Var<T> var(const T& initialValue)
    {
        auto structId = detail::declareStruct<T>(graphData);
        return {graphData,
                structId,
                detail::structValueNode(graphData, structId, initialValue)};
    }

    template <typename T, typename... Rest>
        requires(ShaderHandleLike<T> || ShaderMatrixLike<T>)
    PrivateArray<detail::StoredHandle<T>, 1 + (int) sizeof...(Rest)>
        privateArray(const T& first, const Rest&... rest)
    {
        using Element = detail::StoredHandle<T>;
        constexpr auto size = 1 + (int) sizeof...(Rest);
        auto type = ValueTypeOf<Element>::value;

        auto slot = graphData.addArrayVariable(type, size, graphData.addZero(type));
        auto index = 0;
        auto setNext = [&](const Element& value)
        {
            graphData.assignElement(
                slot, graphData.addIntConstant(index++), value.node);
        };

        setNext(first);
        (setNext(rest), ...);
        return {graphData, slot};
    }

    // Kernels only, made at the top of define() outside any function or block.
    // A function that touches one is called as a statement.
    template <typename T>
    auto moduleVar(const T& initialValue)
    {
        auto scope = detail::ModuleScope {graphData};
        return var(initialValue);
    }

    template <typename T, int Size>
    PrivateArray<T, Size> moduleArray()
    {
        auto scope = detail::ModuleScope {graphData};
        return privateArray<T, Size>();
    }

    template <typename T, typename... Rest>
        requires(ShaderHandleLike<T> || ShaderMatrixLike<T>)
    PrivateArray<detail::StoredHandle<T>, 1 + (int) sizeof...(Rest)>
        moduleArray(const T& first, const Rest&... rest)
    {
        auto scope = detail::ModuleScope {graphData};
        return privateArray(first, rest...);
    }

    template <typename Body>
    void ifThen(const Bool& condition, Body&& body)
    {
        auto block = graphData.pushBlock();
        body();
        graphData.popBlock();

        graphData.addIf(condition.node, block, -1);
    }

    template <typename Then, typename Else>
    void ifThen(const Bool& condition, Then&& whenTrue, Else&& whenFalse)
    {
        auto thenBlock = graphData.pushBlock();
        whenTrue();
        graphData.popBlock();

        auto elseBlock = graphData.pushBlock();
        whenFalse();
        graphData.popBlock();

        graphData.addIf(condition.node, thenBlock, elseBlock);
    }

    // The condition is re-evaluated every iteration.
    template <typename Body>
    void loop(const Bool& condition, Body&& body)
    {
        auto block = graphData.pushBlock(BlockRole::LoopBody);
        body();
        graphData.popBlock();

        graphData.addLoop(condition.node, block);
    }

    // `continuing` runs after the body and every continueLoop, before the
    // condition; it may end with breakLoopIf.
    template <typename Body, typename Continuing>
    void loop(const Bool& condition, Body&& body, Continuing&& continuing)
    {
        auto block = graphData.pushBlock(BlockRole::LoopBody);
        body();
        graphData.popBlock();

        auto continuingBlock = graphData.pushBlock(BlockRole::Continuing);
        continuing();
        graphData.popBlock();

        graphData.addLoop(condition.node, block, continuingBlock);
    }

    // A continueLoop in the body still runs the update.
    template <typename Update, typename Body>
    void forLoop(const Bool& condition, Update&& update, Body&& body)
    {
        loop(condition, std::forward<Body>(body), std::forward<Update>(update));
    }

    void breakLoop();
    void continueLoop();

    // Only as the last statement of a continuing block.
    void breakLoopIf(const Bool& condition);

    // No clause falls through; breakLoop and continueLoop in a clause act on
    // the enclosing loop.
    template <typename... Bodies>
    void switchOn(const Int& selector, const SwitchClause<Bodies>&... clauses)
    {
        recordSwitch(selector.node, [&] { (recordClause(clauses), ...); });
    }

    template <typename... Bodies>
    void switchOn(const UInt& selector, const SwitchClause<Bodies>&... clauses)
    {
        recordSwitch(selector.node, [&] { (recordClause(clauses), ...); });
    }

    template <typename Body>
    void switchOn(const Int& selector, const Vector<SwitchClause<Body>>& clauses)
    {
        recordSwitch(selector.node, [&] { recordClauses(clauses); });
    }

    template <typename Body>
    void switchOn(const UInt& selector, const Vector<SwitchClause<Body>>& clauses)
    {
        recordSwitch(selector.node, [&] { recordClauses(clauses); });
    }

    // A vertex or fragment function returns its outputs as they evaluate here.
    void returnEarly();

    template <ShaderFunctionValue T>
    void returnEarly(const T& value)
    {
        graphData.addReturn(detail::functionValueNode(graphData, value));
    }

    // Signature as Float(Float, Float2); `body` runs once, here.
    template <typename Signature, typename Body>
    ShaderFunction<Signature> function(const std::string& name, Body&& body)
    {
        return detail::FunctionDefinition<Signature>::define(graphData, name, body);
    }

    // Fragment stage only.
    void discard();

    // Statements in `body` go to the vertex function. Texture reads there need
    // an explicit level; derivatives and implicit-level sampling are refused.
    template <typename Body>
    void vertexStage(Body&& body)
    {
        graphData.beginVertexStage();
        body();
        graphData.endVertexStage();
    }

    void position(const Float4& clipPosition);

    void fragment(const Float4& color);

    // `target` is 0 to maxColorAttachments - 1. An Int or UInt value needs an
    // integer attachment of that signedness; an unwritten target is kept.
    template <FragmentOutputValue T>
    void fragment(int target, const T& value)
    {
        const auto& handle = static_cast<const detail::ValueHandle&>(value);
        graphData.setFragmentOutput(
            target, handle.node, ValueTypeOf<ShaderHandle<T>>::value);
    }

    template <FragmentOutputValue T>
    void fragment(int target, const Var<T>& value)
    {
        fragment(target, value.get());
    }

    void discardBelow(const Float& value, float threshold);

    GeneratedShader build() const;

    void setShaderName(const std::string& name) { graphData.setShaderName(name); }

    constexpr const ShaderGraph& graph() const { return graphData; }

private:
    template <typename RecordClauses>
    void recordSwitch(int selector, const RecordClauses& recordClauses)
    {
        auto cases = graphData.pushBlock(BlockRole::Cases);
        recordClauses();
        graphData.popBlock();

        graphData.addSwitch(selector, cases);
    }

    template <typename Body>
    void recordClauses(const Vector<SwitchClause<Body>>& clauses)
    {
        for (const auto& clause: clauses)
            recordClause(clause);
    }

    template <typename Body>
    void recordClause(const SwitchClause<Body>& clause)
    {
        auto block = graphData.pushBlock();
        clause.body();
        graphData.popBlock();

        graphData.addCase(clause.labels, block);
    }

    template <typename T>
    T indexValue(int node)
    {
        auto value = T {};
        value.graph = &graphData;
        value.node = node;
        return value;
    }

    template <AtomicStorage Target>
    AtomicValue<Target> atomic(AtomicOperation operation,
                               const Target& target,
                               const AtomicIndex& index,
                               const AtomicOperand<AtomicValue<Target>>& value)
    {
        auto at = index.nodeOn(graphData);
        auto variables = graphData.addAtomic(operation,
                                             detail::atomicMemoryOf(target),
                                             target.slot,
                                             at,
                                             value.nodeOn(graphData));

        return indexValue<AtomicValue<Target>>(
            graphData.addVarRead(variables.previous));
    }

    template <typename T>
    T fold(GroupReduction operation,
           const T& value,
           ReductionScope scope = ReductionScope::Group)
    {
        auto result = graphData.addGroupReduction(
            operation, ValueTypeOf<T>::value, value.node, scope);

        return indexValue<T>(graphData.addVarRead(result));
    }

    template <typename T>
    T simdFold(GroupReduction operation, const T& value)
    {
        return fold(operation, value, ReductionScope::Simd);
    }

    template <typename T>
    T loadUniformly(int slot, int index)
    {
        auto variable = graphData.addWorkgroupUniformLoad(slot, index);
        return indexValue<T>(graphData.addVarRead(variable));
    }

    ShaderGraph graphData;
};
} // namespace eacp::GPU
