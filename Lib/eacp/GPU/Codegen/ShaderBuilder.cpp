#include "ShaderBuilder.h"

#include "../Pipeline/VertexLayout.h"
#include "PackedVertex.h"
#include "ShaderEmitter.h"

namespace eacp::GPU
{
namespace
{
VertexLayout buildVertexLayout(const ShaderGraph& graph)
{
    auto layout = VertexLayout {};

    // Group inputs by slot: each slot's attributes accumulate their offsets in
    // declaration order, and the slot's stride is the sum of its byte sizes.
    // Step rate is inherited from the first attribute assigned to a slot -
    // callers who pass explicit bufferIndex are responsible for keeping all
    // attributes in a given slot at the same rate.
    auto perSlotOffsets = Vector<int> {};
    auto perSlotRates = Vector<StepRate> {};
    auto sawInstance = false;

    for (auto i = 0; i < graph.inputs().size(); ++i)
    {
        auto type = graph.inputs()[i];
        auto rate = graph.inputStepRates()[i];
        auto slot = graph.inputBufferIndices()[i];

        while (perSlotOffsets.size() <= slot)
        {
            perSlotOffsets.add(0);
            perSlotRates.add(StepRate::PerVertex);
        }

        // First attribute in a slot establishes its step rate; every later
        // attribute must match. Mixing PerVertex + PerInstance in a single
        // slot would produce a subtly wrong pipeline that each backend
        // resolves differently - a silent cross-platform footgun. Loud in
        // Debug matches the assert-on-unhandled-mode convention added in
        // the BlendModes PR.
        auto firstInSlot = perSlotOffsets[slot] == 0;
        if (firstInSlot)
        {
            perSlotRates[slot] = rate;
        }
        else
        {
            assert(perSlotRates[slot] == rate
                   && "eacp: attributes in a single vertex-buffer slot must "
                      "share a step rate (all PerVertex or all PerInstance)");
        }

        layout.attribute(toVertexFormat(type), perSlotOffsets[slot], slot);
        perSlotOffsets[slot] += byteSize(type);

        if (rate == StepRate::PerInstance)
            sawInstance = true;
    }

    if (sawInstance)
    {
        // Multi-slot layout: publish stride + rate for every slot the graph
        // populated. Empty leading slots (rare) get PerVertex + stride 0 by
        // default, which is a safe no-op for backends.
        for (auto slot = 0; slot < perSlotOffsets.size(); ++slot)
            layout.buffer(slot, perSlotOffsets[slot], perSlotRates[slot]);
    }
    else
    {
        // Single-buffer shortcut: keep the pre-instancing shape (buffers empty,
        // stride populated) so existing single-buffer consumers see no change.
        layout.stride = perSlotOffsets.empty() ? 0 : perSlotOffsets[0];
    }

    return layout;
}

ShaderSource shaderSourceFor(const ShaderGraph& graph, ShaderBackend backend)
{
    switch (backend)
    {
        case ShaderBackend::Metal:
            return ShaderSource::msl(emitMetal(graph));
        case ShaderBackend::DirectX:
            return ShaderSource::hlsl(emitHlsl(graph));
        case ShaderBackend::Vulkan:
            return ShaderSource::glsl(emitGlsl(graph));
        case ShaderBackend::WebGPU:
            return ShaderSource::wgsl(emitWgsl(graph));
    }

    return ShaderSource::glsl(emitGlsl(graph));
}
} // namespace

void ShaderBuilder::position(const Float4& clipPosition)
{
    graphData.setPosition(clipPosition.node);
}

void ShaderBuilder::fragment(const Float4& color)
{
    fragment(0, color);
}

void ShaderBuilder::fragmentDepth(const Float& depth)
{
    graphData.setFragmentDepth(depth.node);
}

void ShaderBuilder::fragmentSampleMask(const UInt& mask)
{
    graphData.setSampleMask(mask.node);
}

// WebGPU has no hardware ray queries, so a shader that traces is its compute
// fallback there and nothing else; elsewhere the fallback rides beside it for
// a device that takes it.
GeneratedShader buildShader(const ShaderGraph& graph, ShaderBackend backend)
{
    if (!graph.usesRayQueries())
        return buildShaderAsIs(graph, backend);

    const auto lowered = graph.withRayQueriesLowered();

    if (backend == ShaderBackend::WebGPU)
        return buildShaderAsIs(lowered, backend);

    auto result = buildShaderAsIs(graph, backend);
    result.rayQueryFallback =
        std::make_shared<GeneratedShader>(buildShaderAsIs(lowered, backend));
    return result;
}

const GeneratedShader& GeneratedShader::forRayQueries(bool fallback) const
{
    return fallback && rayQueryFallback != nullptr ? *rayQueryFallback : *this;
}

GeneratedShader buildShaderAsIs(const ShaderGraph& graph, ShaderBackend backend)
{
    auto source = shaderSourceFor(graph, backend);
    source.name = graph.shaderName();
    source.usesRayQueries = graph.usesRayQueries();

    if (!graph.overrides().empty())
        source.withPipelineConstants();

    auto result = GeneratedShader {};
    result.reflection = reflectShader(graph);

    if (graph.isCompute())
    {
        source.withCompute("computeMain").withThreadGroup(graph.threadGroupShape());
        result.source = std::move(source);
        return result;
    }

    source.withVertex("vertexMain").withFragment("fragmentMain");
    result.source = std::move(source);
    result.vertexLayout = buildVertexLayout(graph);
    return result;
}

DispatchRank GeneratedShader::dispatchRank() const
{
    return reflection.dispatchRank;
}

bool GeneratedShader::vertexReadsUniforms() const
{
    const auto* block = reflection.findBinding(BindingKind::UniformBlock, 0);
    return block != nullptr && block->stages.vertex;
}

bool GeneratedShader::fragmentReadsUniforms() const
{
    const auto* block = reflection.findBinding(BindingKind::UniformBlock, 0);
    return block != nullptr && block->stages.fragment;
}

bool GeneratedShader::vertexReadsTexture(int slot) const
{
    for (const auto& binding: reflection.bindings)
        if (binding.isTextureSlot() && binding.slot == slot)
            return binding.stages.vertex;

    return false;
}

GeneratedShader ShaderBuilder::build() const
{
    return buildShader(graphData, detail::nativeShaderBackend());
}

Texture2D ShaderBuilder::texture(TextureSampling sampling)
{
    return {&graphData, graphData.addTexture(sampling)};
}

TextureCube ShaderBuilder::cubeTexture(TextureSampling sampling)
{
    return {&graphData, graphData.addCubeTexture(sampling)};
}

TextureDepth2D ShaderBuilder::depthTexture(TextureSampling sampling)
{
    return {&graphData, graphData.addDepthTexture(sampling)};
}

Texture2DArray ShaderBuilder::textureArray(TextureSampling sampling)
{
    return {&graphData, graphData.addArrayTexture(sampling)};
}

TextureDepth2DArray ShaderBuilder::depthTextureArray(TextureSampling sampling)
{
    return {&graphData, graphData.addDepthArrayTexture(sampling)};
}

detail::TextureHandle ShaderBuilder::textureOfKind(TextureKind kind,
                                                   TextureSampling sampling)
{
    return {&graphData, graphData.addTextureOfKind(kind, sampling)};
}

detail::TextureHandle
    ShaderBuilder::storageTextureOf(const StorageTextureLayout& layout)
{
    return {&graphData,
            graphData.addStorageTexture(layout.kind, layout.format, layout.access)};
}

detail::SamplerHandle ShaderBuilder::samplerOf(bool comparison)
{
    return {&graphData, graphData.addSampler(comparison)};
}

SamplerBinding ShaderBuilder::sampler()
{
    return {samplerOf(false)};
}

ComparisonSamplerBinding ShaderBuilder::comparisonSampler()
{
    return {samplerOf(true)};
}

Texture3D ShaderBuilder::texture3D(TextureSampling sampling)
{
    return {textureOfKind(TextureKind::Texture3D, sampling)};
}

TextureCubeArray ShaderBuilder::cubeTextureArray(TextureSampling sampling)
{
    return {textureOfKind(TextureKind::CubeArray, sampling)};
}

TextureDepthCube ShaderBuilder::depthCubeTexture(TextureSampling sampling)
{
    return {textureOfKind(TextureKind::DepthCube, sampling)};
}

TextureDepthCubeArray ShaderBuilder::depthCubeTextureArray(TextureSampling sampling)
{
    return {textureOfKind(TextureKind::DepthCubeArray, sampling)};
}

Float4 ShaderBuilder::fragmentCoordinate()
{
    return indexValue<Float4>(
        graphData.addBuiltIn(ShaderBuiltIn::FragmentCoordinate));
}

UInt ShaderBuilder::vertexId()
{
    return indexValue<UInt>(graphData.addBuiltIn(ShaderBuiltIn::VertexId));
}

UInt ShaderBuilder::instanceId()
{
    return indexValue<UInt>(graphData.addBuiltIn(ShaderBuiltIn::InstanceId));
}

Bool ShaderBuilder::frontFacing()
{
    return indexValue<Bool>(graphData.addBuiltIn(ShaderBuiltIn::FrontFacing));
}

UInt ShaderBuilder::sampleIndex()
{
    return indexValue<UInt>(graphData.addBuiltIn(ShaderBuiltIn::SampleIndex));
}

UInt ShaderBuilder::sampleMask()
{
    return indexValue<UInt>(graphData.addBuiltIn(ShaderBuiltIn::SampleMask));
}

UInt ShaderBuilder::localIndex()
{
    return indexValue<UInt>(graphData.addBuiltIn(ShaderBuiltIn::LocalIndex));
}

UInt3 ShaderBuilder::groupCount()
{
    return indexValue<UInt3>(graphData.addBuiltIn(ShaderBuiltIn::GroupCount));
}

UInt ShaderBuilder::simdLaneIndex()
{
    return indexValue<UInt>(graphData.addBuiltIn(ShaderBuiltIn::SimdLaneIndex));
}

UInt ShaderBuilder::simdGroupSize()
{
    return indexValue<UInt>(graphData.addBuiltIn(ShaderBuiltIn::SimdGroupSize));
}

UInt ShaderBuilder::threadId()
{
    auto value = UInt {};
    value.graph = &graphData;
    value.node = graphData.addThreadId();
    return value;
}

ThreadPosition ShaderBuilder::threadPosition()
{
    auto position = ThreadPosition {};

    position.x.graph = &graphData;
    position.x.node = graphData.addThreadPosition(0);
    position.y.graph = &graphData;
    position.y.node = graphData.addThreadPosition(1);

    return position;
}

ThreadPosition3 ShaderBuilder::threadPosition3()
{
    auto position = ThreadPosition3 {};

    position.x.graph = &graphData;
    position.x.node = graphData.addThreadPosition3(0);
    position.y.graph = &graphData;
    position.y.node = graphData.addThreadPosition3(1);
    position.z.graph = &graphData;
    position.z.node = graphData.addThreadPosition3(2);

    return position;
}

UInt2 ShaderBuilder::threadId2()
{
    return indexValue<UInt2>(graphData.addThreadId2());
}

UInt3 ShaderBuilder::threadId3()
{
    return indexValue<UInt3>(graphData.addThreadId3());
}

UInt ShaderBuilder::localId()
{
    auto value = UInt {};
    value.graph = &graphData;
    value.node = graphData.addLocalId();
    return value;
}

ThreadPosition ShaderBuilder::localPosition()
{
    auto position = ThreadPosition {};

    position.x.graph = &graphData;
    position.x.node = graphData.addLocalPosition(0);
    position.y.graph = &graphData;
    position.y.node = graphData.addLocalPosition(1);

    return position;
}

ThreadPosition3 ShaderBuilder::localPosition3()
{
    auto position = ThreadPosition3 {};

    position.x.graph = &graphData;
    position.x.node = graphData.addLocalPosition3(0);
    position.y.graph = &graphData;
    position.y.node = graphData.addLocalPosition3(1);
    position.z.graph = &graphData;
    position.z.node = graphData.addLocalPosition3(2);

    return position;
}

UInt ShaderBuilder::groupId()
{
    auto value = UInt {};
    value.graph = &graphData;
    value.node = graphData.addGroupId();
    return value;
}

ThreadPosition ShaderBuilder::groupPosition()
{
    auto position = ThreadPosition {};

    position.x.graph = &graphData;
    position.x.node = graphData.addGroupPosition(0);
    position.y.graph = &graphData;
    position.y.node = graphData.addGroupPosition(1);

    return position;
}

ThreadPosition3 ShaderBuilder::groupPosition3()
{
    auto position = ThreadPosition3 {};

    position.x.graph = &graphData;
    position.x.node = graphData.addGroupPosition3(0);
    position.y.graph = &graphData;
    position.y.node = graphData.addGroupPosition3(1);
    position.z.graph = &graphData;
    position.z.node = graphData.addGroupPosition3(2);

    return position;
}

UInt2 ShaderBuilder::localId2()
{
    return indexValue<UInt2>(graphData.addLocalId2());
}

UInt3 ShaderBuilder::localId3()
{
    return indexValue<UInt3>(graphData.addLocalId3());
}

UInt2 ShaderBuilder::groupId2()
{
    return indexValue<UInt2>(graphData.addGroupId2());
}

UInt3 ShaderBuilder::groupId3()
{
    return indexValue<UInt3>(graphData.addGroupId3());
}

UInt ShaderBuilder::gridCount()
{
    auto value = UInt {};
    value.graph = &graphData;
    value.node = graphData.addGridExtent(DispatchRank::OneD, 0);
    return value;
}

UInt ShaderBuilder::gridWidth()
{
    auto value = UInt {};
    value.graph = &graphData;
    value.node = graphData.addGridExtent(DispatchRank::TwoD, 0);
    return value;
}

UInt ShaderBuilder::gridHeight()
{
    auto value = UInt {};
    value.graph = &graphData;
    value.node = graphData.addGridExtent(DispatchRank::TwoD, 1);
    return value;
}

UInt ShaderBuilder::gridDepth()
{
    auto value = UInt {};
    value.graph = &graphData;
    value.node = graphData.addGridExtent(DispatchRank::ThreeD, 2);
    return value;
}

void ShaderBuilder::setThreadGroupShape(ThreadGroupShape shape)
{
    graphData.setThreadGroupShape(shape);
}

ThreadGroupShape ShaderBuilder::threadGroupShape() const
{
    return graphData.threadGroupShape();
}

void ShaderBuilder::barrier(BarrierMemory memory)
{
    graphData.addBarrier(memory);
}

void ShaderBuilder::storageBarrier()
{
    graphData.addBarrier(BarrierMemory::Storage);
}

Float ShaderBuilder::groupSum(const Float& value)
{
    return fold(GroupReduction::Sum, value);
}

Float ShaderBuilder::groupMax(const Float& value)
{
    return fold(GroupReduction::Max, value);
}

Float ShaderBuilder::groupMin(const Float& value)
{
    return fold(GroupReduction::Min, value);
}

UInt ShaderBuilder::groupSum(const UInt& value)
{
    return fold(GroupReduction::Sum, value);
}

UInt ShaderBuilder::groupMax(const UInt& value)
{
    return fold(GroupReduction::Max, value);
}

UInt ShaderBuilder::groupMin(const UInt& value)
{
    return fold(GroupReduction::Min, value);
}

Float ShaderBuilder::simdSum(const Float& value)
{
    return simdFold(GroupReduction::Sum, value);
}

Float ShaderBuilder::simdMax(const Float& value)
{
    return simdFold(GroupReduction::Max, value);
}

Float ShaderBuilder::simdMin(const Float& value)
{
    return simdFold(GroupReduction::Min, value);
}

UInt ShaderBuilder::simdSum(const UInt& value)
{
    return simdFold(GroupReduction::Sum, value);
}

UInt ShaderBuilder::simdMax(const UInt& value)
{
    return simdFold(GroupReduction::Max, value);
}

UInt ShaderBuilder::simdMin(const UInt& value)
{
    return simdFold(GroupReduction::Min, value);
}

UInt ShaderBuilder::simdGroupIndex()
{
    return indexValue<UInt>(graphData.addSimdGroupIndex());
}

SimdMatrix ShaderBuilder::simdMatrix(float fill)
{
    return {&graphData, graphData.addSimdMatrixFill(graphData.addConstant(fill))};
}

SimdMatrix ShaderBuilder::simdMatrix(const Shared<Float>& tile,
                                     const UInt& offset,
                                     const UInt& rowStride)
{
    return {&graphData,
            graphData.addSimdMatrixLoad(
                SimdMatrixMemory::Shared, tile.slot, offset.node, rowStride.node)};
}

SimdMatrix ShaderBuilder::simdMatrix(const InputBuffer& buffer,
                                     const UInt& offset,
                                     const UInt& rowStride)
{
    return {&graphData,
            graphData.addSimdMatrixLoad(
                SimdMatrixMemory::Buffer, buffer.slot, offset.node, rowStride.node)};
}

SimdMatrix ShaderBuilder::simdMatrix(const OutputBuffer& buffer,
                                     const UInt& offset,
                                     const UInt& rowStride)
{
    return {&graphData,
            graphData.addSimdMatrixLoad(
                SimdMatrixMemory::Buffer, buffer.slot, offset.node, rowStride.node)};
}

SimdMatrix ShaderBuilder::simdMatrixHalf(const InputBuffer& buffer,
                                         const UInt& offset,
                                         const UInt& rowStride)
{
    return {&graphData,
            graphData.addSimdMatrixLoad(SimdMatrixMemory::Buffer,
                                        buffer.slot,
                                        offset.node,
                                        rowStride.node,
                                        SimdMatrixElement::Half)};
}

SimdMatrix ShaderBuilder::simdMatrixBFloat16(const InputBuffer& buffer,
                                             const UInt& offset,
                                             const UInt& rowStride)
{
    return {&graphData,
            graphData.addSimdMatrixLoad(SimdMatrixMemory::Buffer,
                                        buffer.slot,
                                        offset.node,
                                        rowStride.node,
                                        SimdMatrixElement::BFloat16)};
}

void ShaderBuilder::multiplyAccumulate(const SimdMatrix& accumulator,
                                       const SimdMatrix& left,
                                       const SimdMatrix& right)
{
    graphData.addSimdMatrixMultiplyAdd(accumulator.slot, left.slot, right.slot);
}

void ShaderBuilder::write(const OutputBuffer& buffer,
                          const UInt& offset,
                          const UInt& rowStride,
                          const SimdMatrix& value)
{
    graphData.addSimdMatrixStore(value.slot,
                                 SimdMatrixMemory::Buffer,
                                 buffer.slot,
                                 offset.node,
                                 rowStride.node);
}

void ShaderBuilder::write(const Shared<Float>& tile,
                          const UInt& offset,
                          const UInt& rowStride,
                          const SimdMatrix& value)
{
    graphData.addSimdMatrixStore(value.slot,
                                 SimdMatrixMemory::Shared,
                                 tile.slot,
                                 offset.node,
                                 rowStride.node);
}

AccelerationStructure ShaderBuilder::accelerationStructure()
{
    return {&graphData, graphData.addAccelerationStructure()};
}

InputBuffer ShaderBuilder::inputBuffer()
{
    return {&graphData, graphData.addStorageBuffer(BufferAccess::Read)};
}

OutputBuffer ShaderBuilder::outputBuffer()
{
    return {&graphData, graphData.addStorageBuffer(BufferAccess::Write)};
}

UIntInputBuffer ShaderBuilder::uintInputBuffer()
{
    return {&graphData,
            graphData.addStorageBuffer(BufferAccess::Read, ValueType::UInt)};
}

UIntOutputBuffer ShaderBuilder::uintOutputBuffer()
{
    return {&graphData,
            graphData.addStorageBuffer(BufferAccess::Write, ValueType::UInt)};
}

IntInputBuffer ShaderBuilder::intInputBuffer()
{
    return {&graphData,
            graphData.addStorageBuffer(BufferAccess::Read, ValueType::Int)};
}

IntOutputBuffer ShaderBuilder::intOutputBuffer()
{
    return {&graphData,
            graphData.addStorageBuffer(BufferAccess::Write, ValueType::Int)};
}

HalfInputBuffer ShaderBuilder::halfInputBuffer()
{
    return {&graphData,
            graphData.addStorageBuffer(BufferAccess::Read, ValueType::Half)};
}

HalfOutputBuffer ShaderBuilder::halfOutputBuffer()
{
    return {&graphData,
            graphData.addStorageBuffer(BufferAccess::Write, ValueType::Half)};
}

detail::StructBufferHandle ShaderBuilder::structBuffer(BufferAccess access,
                                                       int (*declare)(ShaderGraph&))
{
    return {&graphData, graphData.addStructBuffer(access, declare(graphData))};
}

AtomicBuffer ShaderBuilder::atomicBuffer()
{
    return {&graphData,
            graphData.addStorageBuffer(BufferAccess::Atomic, ValueType::UInt)};
}

IntAtomicBuffer ShaderBuilder::intAtomicBuffer()
{
    return {&graphData,
            graphData.addStorageBuffer(BufferAccess::Atomic, ValueType::Int)};
}

WritableTexture2D ShaderBuilder::writableTexture()
{
    return {&graphData, graphData.addWritableTexture()};
}

void ShaderBuilder::write(const OutputBuffer& buffer,
                          const UInt& index,
                          const Float& value)
{
    graphData.addStore(buffer.slot, index.node, value.node);
}

void ShaderBuilder::write(const OutputBuffer& buffer,
                          const UInt& index,
                          const Float2& value)
{
    auto base = index * 2u;
    graphData.addRecordStore(buffer.slot,
                             {base.node, (base + 1u).node},
                             {value.x().node, value.y().node},
                             value.node);
}

void ShaderBuilder::write(const OutputBuffer& buffer,
                          const UInt& index,
                          const Float3& value)
{
    auto base = index * 3u;
    graphData.addRecordStore(buffer.slot,
                             {base.node, (base + 1u).node, (base + 2u).node},
                             {value.x().node, value.y().node, value.z().node},
                             value.node);
}

void ShaderBuilder::write(const OutputBuffer& buffer,
                          const UInt& index,
                          const Float4& value)
{
    auto base = index * 4u;
    graphData.addRecordStore(
        buffer.slot,
        {base.node, (base + 1u).node, (base + 2u).node, (base + 3u).node},
        {value.x().node, value.y().node, value.z().node, value.w().node},
        value.node);
}

void ShaderBuilder::write2(const OutputBuffer& buffer,
                           const UInt& index,
                           const Float2& value)
{
    graphData.addVectorStore(buffer.slot, (index * 2u).node, value.node);
}

void ShaderBuilder::write3(const OutputBuffer& buffer,
                           const UInt& index,
                           const Float3& value)
{
    graphData.addVectorStore(buffer.slot, (index * 3u).node, value.node);
}

void ShaderBuilder::write4(const OutputBuffer& buffer,
                           const UInt& index,
                           const Float4& value)
{
    graphData.addVectorStore(buffer.slot, (index * 4u).node, value.node);
}

void ShaderBuilder::writeHalf2(const OutputBuffer& buffer,
                               const UInt& index,
                               const Float2& value)
{
    write(buffer, index, asFloat(packHalf2(value)));
}

void ShaderBuilder::writeBFloat16x2(const OutputBuffer& buffer,
                                    const UInt& index,
                                    const Float2& value)
{
    write(buffer, index, asFloat(packBFloat16x2(value)));
}

void ShaderBuilder::writeInt8x4(const OutputBuffer& buffer,
                                const UInt& index,
                                const Int4& value)
{
    write(buffer, index, asFloat(packInt8x4(value)));
}

void ShaderBuilder::writeUInt8x4(const OutputBuffer& buffer,
                                 const UInt& index,
                                 const UInt4& value)
{
    write(buffer, index, asFloat(packUInt8x4(value)));
}

void ShaderBuilder::writeHalf4(const OutputBuffer& buffer,
                               const UInt& index,
                               const Float4& value)
{
    write2(buffer,
           index,
           float2(asFloat(packHalf2(value.xy())), asFloat(packHalf2(value.zw()))));
}

void ShaderBuilder::writeBFloat16x4(const OutputBuffer& buffer,
                                    const UInt& index,
                                    const Float4& value)
{
    write2(buffer,
           index,
           float2(asFloat(packBFloat16x2(value.xy())),
                  asFloat(packBFloat16x2(value.zw()))));
}

void ShaderBuilder::writeInt8x8(const OutputBuffer& buffer,
                                const UInt& index,
                                const Int4& low,
                                const Int4& high)
{
    write2(
        buffer, index, float2(asFloat(packInt8x4(low)), asFloat(packInt8x4(high))));
}

void ShaderBuilder::writeUInt8x8(const OutputBuffer& buffer,
                                 const UInt& index,
                                 const UInt4& low,
                                 const UInt4& high)
{
    write2(buffer,
           index,
           float2(asFloat(packUInt8x4(low)), asFloat(packUInt8x4(high))));
}

void ShaderBuilder::writeInt8x16(const OutputBuffer& buffer,
                                 const UInt& index,
                                 const Int4& a,
                                 const Int4& b,
                                 const Int4& c,
                                 const Int4& d)
{
    write4(buffer,
           index,
           float4(asFloat(packInt8x4(a)),
                  asFloat(packInt8x4(b)),
                  asFloat(packInt8x4(c)),
                  asFloat(packInt8x4(d))));
}

void ShaderBuilder::writeUInt8x16(const OutputBuffer& buffer,
                                  const UInt& index,
                                  const UInt4& a,
                                  const UInt4& b,
                                  const UInt4& c,
                                  const UInt4& d)
{
    write4(buffer,
           index,
           float4(asFloat(packUInt8x4(a)),
                  asFloat(packUInt8x4(b)),
                  asFloat(packUInt8x4(c)),
                  asFloat(packUInt8x4(d))));
}

void ShaderBuilder::write(const UIntOutputBuffer& buffer,
                          const UInt& index,
                          const UInt& value)
{
    graphData.addStore(buffer.slot, index.node, value.node);
}

void ShaderBuilder::write(const UIntOutputBuffer& buffer,
                          const UInt& index,
                          unsigned value)
{
    write(buffer, index, buffer.literal(value));
}

void ShaderBuilder::write(const UIntOutputBuffer& buffer,
                          unsigned index,
                          const UInt& value)
{
    write(buffer, buffer.literal(index), value);
}

void ShaderBuilder::write(const UIntOutputBuffer& buffer,
                          unsigned index,
                          unsigned value)
{
    write(buffer, buffer.literal(index), buffer.literal(value));
}

void ShaderBuilder::write(const UIntOutputBuffer& buffer,
                          const UInt& index,
                          const UInt2& value)
{
    auto base = index * 2u;
    graphData.addRecordStore(buffer.slot,
                             {base.node, (base + 1u).node},
                             {value.x().node, value.y().node},
                             value.node);
}

void ShaderBuilder::write(const UIntOutputBuffer& buffer,
                          const UInt& index,
                          const UInt3& value)
{
    auto base = index * 3u;
    graphData.addRecordStore(buffer.slot,
                             {base.node, (base + 1u).node, (base + 2u).node},
                             {value.x().node, value.y().node, value.z().node},
                             value.node);
}

void ShaderBuilder::write(const UIntOutputBuffer& buffer,
                          const UInt& index,
                          const UInt4& value)
{
    auto base = index * 4u;
    graphData.addRecordStore(
        buffer.slot,
        {base.node, (base + 1u).node, (base + 2u).node, (base + 3u).node},
        {value.x().node, value.y().node, value.z().node, value.w().node},
        value.node);
}

void ShaderBuilder::write2(const UIntOutputBuffer& buffer,
                           const UInt& index,
                           const UInt2& value)
{
    graphData.addVectorStore(buffer.slot, (index * 2u).node, value.node);
}

void ShaderBuilder::write3(const UIntOutputBuffer& buffer,
                           const UInt& index,
                           const UInt3& value)
{
    graphData.addVectorStore(buffer.slot, (index * 3u).node, value.node);
}

void ShaderBuilder::write4(const UIntOutputBuffer& buffer,
                           const UInt& index,
                           const UInt4& value)
{
    graphData.addVectorStore(buffer.slot, (index * 4u).node, value.node);
}

void ShaderBuilder::write(const IntOutputBuffer& buffer,
                          const UInt& index,
                          const Int& value)
{
    graphData.addStore(buffer.slot, index.node, value.node);
}

void ShaderBuilder::write(const IntOutputBuffer& buffer,
                          const UInt& index,
                          int value)
{
    write(buffer, index, buffer.literal(value));
}

void ShaderBuilder::write(const IntOutputBuffer& buffer,
                          unsigned index,
                          const Int& value)
{
    write(buffer, buffer.index(index), value);
}

void ShaderBuilder::write(const IntOutputBuffer& buffer, unsigned index, int value)
{
    write(buffer, buffer.index(index), buffer.literal(value));
}

void ShaderBuilder::write(const IntOutputBuffer& buffer,
                          const UInt& index,
                          const Int2& value)
{
    auto base = index * 2u;
    graphData.addRecordStore(buffer.slot,
                             {base.node, (base + 1u).node},
                             {value.x().node, value.y().node},
                             value.node);
}

void ShaderBuilder::write(const IntOutputBuffer& buffer,
                          const UInt& index,
                          const Int3& value)
{
    auto base = index * 3u;
    graphData.addRecordStore(buffer.slot,
                             {base.node, (base + 1u).node, (base + 2u).node},
                             {value.x().node, value.y().node, value.z().node},
                             value.node);
}

void ShaderBuilder::write(const IntOutputBuffer& buffer,
                          const UInt& index,
                          const Int4& value)
{
    auto base = index * 4u;
    graphData.addRecordStore(
        buffer.slot,
        {base.node, (base + 1u).node, (base + 2u).node, (base + 3u).node},
        {value.x().node, value.y().node, value.z().node, value.w().node},
        value.node);
}

void ShaderBuilder::write2(const IntOutputBuffer& buffer,
                           const UInt& index,
                           const Int2& value)
{
    graphData.addVectorStore(buffer.slot, (index * 2u).node, value.node);
}

void ShaderBuilder::write3(const IntOutputBuffer& buffer,
                           const UInt& index,
                           const Int3& value)
{
    graphData.addVectorStore(buffer.slot, (index * 3u).node, value.node);
}

void ShaderBuilder::write4(const IntOutputBuffer& buffer,
                           const UInt& index,
                           const Int4& value)
{
    graphData.addVectorStore(buffer.slot, (index * 4u).node, value.node);
}

void ShaderBuilder::write(const HalfOutputBuffer& buffer,
                          const UInt& index,
                          const Half& value)
{
    graphData.addStore(buffer.slot, index.node, value.node);
}

void ShaderBuilder::write(const HalfOutputBuffer& buffer,
                          const UInt& index,
                          float value)
{
    graphData.addStore(buffer.slot, index.node, graphData.addHalfConstant(value));
}

void ShaderBuilder::write(const HalfOutputBuffer& buffer,
                          unsigned index,
                          const Half& value)
{
    write(buffer, buffer.index(index), value);
}

void ShaderBuilder::write(const HalfOutputBuffer& buffer,
                          const UInt& index,
                          const Half2& value)
{
    auto base = index * 2u;
    graphData.addRecordStore(buffer.slot,
                             {base.node, (base + 1u).node},
                             {value.x().node, value.y().node},
                             value.node);
}

void ShaderBuilder::write(const HalfOutputBuffer& buffer,
                          const UInt& index,
                          const Half3& value)
{
    auto base = index * 3u;
    graphData.addRecordStore(buffer.slot,
                             {base.node, (base + 1u).node, (base + 2u).node},
                             {value.x().node, value.y().node, value.z().node},
                             value.node);
}

void ShaderBuilder::write(const HalfOutputBuffer& buffer,
                          const UInt& index,
                          const Half4& value)
{
    auto base = index * 4u;
    graphData.addRecordStore(
        buffer.slot,
        {base.node, (base + 1u).node, (base + 2u).node, (base + 3u).node},
        {value.x().node, value.y().node, value.z().node, value.w().node},
        value.node);
}

void ShaderBuilder::write(const WritableTexture2D& texture,
                          const UInt& x,
                          const UInt& y,
                          const Float4& color)
{
    graphData.addTextureStore(texture.slot, x.node, y.node, color.node);
}

detail::ValueHandle ShaderBuilder::addVertexInput(ValueType type)
{
    return {&graphData, graphData.addInput(type)};
}

detail::ValueHandle ShaderBuilder::addInstanceInput(ValueType type, int bufferIndex)
{
    return {&graphData, graphData.addInstanceInput(type, bufferIndex)};
}

detail::ValueHandle ShaderBuilder::addUniform(ValueType type)
{
    return {&graphData, graphData.addUniform(type)};
}

Float ShaderBuilder::constant(float value)
{
    auto result = Float {};
    result.graph = &graphData;
    result.node = graphData.addConstant(value);
    return result;
}

Half ShaderBuilder::halfConstant(float value)
{
    auto result = Half {};
    result.graph = &graphData;
    result.node = graphData.addHalfConstant(value);
    return result;
}

Bool ShaderBuilder::boolean(bool value)
{
    auto result = Bool {};
    result.graph = &graphData;
    result.node = graphData.addBoolConstant(value);
    return result;
}

Int ShaderBuilder::integer(int value)
{
    auto result = Int {};
    result.graph = &graphData;
    result.node = graphData.addIntConstant(value);
    return result;
}

UInt ShaderBuilder::unsignedInteger(unsigned value)
{
    auto result = UInt {};
    result.graph = &graphData;
    result.node = graphData.addUIntConstant(value);
    return result;
}

Var<Float> ShaderBuilder::var(float initialValue)
{
    return {graphData, ValueType::Float, graphData.addConstant(initialValue)};
}

Var<Bool> ShaderBuilder::var(bool initialValue)
{
    return {graphData, ValueType::Bool, graphData.addBoolConstant(initialValue)};
}

Var<Int> ShaderBuilder::var(int initialValue)
{
    return {graphData, ValueType::Int, graphData.addIntConstant(initialValue)};
}

Var<UInt> ShaderBuilder::var(unsigned initialValue)
{
    return {graphData, ValueType::UInt, graphData.addUIntConstant(initialValue)};
}

void ShaderBuilder::breakLoop()
{
    graphData.addBreak();
}

void ShaderBuilder::continueLoop()
{
    graphData.addContinue();
}

void ShaderBuilder::breakLoopIf(const Bool& condition)
{
    graphData.addBreakIf(condition.node);
}

void ShaderBuilder::returnEarly()
{
    graphData.addReturn();
}

void ShaderBuilder::discard()
{
    graphData.addDiscard();
}

void ShaderBuilder::discardBelow(const Float& value, float threshold)
{
    graphData.setDiscard(value.node, threshold);
}
} // namespace eacp::GPU
