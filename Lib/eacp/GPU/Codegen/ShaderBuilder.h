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
// The platform's backend (Metal on Apple, DirectX on Windows, Vulkan everywhere
// else). Defined per-platform in ShaderBuilder-Apple.cpp / -Windows.cpp /
// -Linux.cpp, mirroring the rest of the GPU module, so build() needs no
// preprocessor branch.
ShaderBackend nativeShaderBackend();

// The C++ type an override of handle type T takes its default and its value
// in, and its encoding as a pipeline constant.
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

// The variables made while one is alive have module scope
// (ShaderGraph::beginModuleScope).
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

// The handle types an override can be: the five scalars WGSL allows.
template <typename T>
concept OverridableHandle = requires { typename detail::OverrideDefault<T>::type; };

// What a fragment writes to a colour target: a Float to Float4, an Int to Int4
// or a UInt to UInt4, or a Uniform<> of one.
template <typename T>
concept FragmentOutputValue =
    ShaderHandleLike<T> && isFragmentOutputType(ValueTypeOf<ShaderHandle<T>>::value);

// What ShaderBuilder::build() returns for a graph, in the dialect `backend`
// compiles rather than the platform's own: build() is this with
// detail::nativeShaderBackend(), so an offline compiler that hashes this text
// hashes exactly what the runtime will be handed. A graph that traces rays is
// its compute fallback alone on WebGPU and carries that fallback beside it
// elsewhere (GeneratedShader::rayQueryFallback).
GeneratedShader buildShader(const ShaderGraph& graph, ShaderBackend backend);

// The same without the fallback: the graph emitted exactly as it stands.
GeneratedShader buildShaderAsIs(const ShaderGraph& graph, ShaderBackend backend);

// One clause of a switchOn: the integer literals it is taken for, or the
// default, and the body it records. Made by caseOf and defaultCase, and
// recorded only once switchOn runs, in the order the clauses are written.
template <typename Body>
struct SwitchClause
{
    SwitchClause(CaseLabels labelsToUse, Body bodyToUse)
        : labels(std::move(labelsToUse))
        , body(std::move(bodyToUse))
    {
    }

    // A clause of another body, so a caseOf of a lambda can join SwitchCases.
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

// A switch's clauses gathered at runtime, for a switch whose cases are only
// known while the shader is being built.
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

// The string-free authoring entry point. Declare vertex inputs, uniforms and
// varyings by call order, write the position and fragment outputs with value-type
// expressions, then build() emits the current backend's source and the matching
// vertex layout. No native shader files, no string literals at the call site.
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

    // Per-instance sibling of vertexInput<T>. The returned handle behaves
    // identically in shader expressions; the emitted VertexLayout routes
    // instance inputs to a dedicated buffer slot with PerInstance step rate,
    // so the caller binds a separate per-instance buffer at that slot.
    //
    // The zero-arg form auto-assigns slot 1 (the common case: one per-instance
    // buffer alongside the per-vertex buffer at slot 0). Pass an explicit
    // bufferIndex when a shader needs multiple per-instance streams in
    // distinct buffers (e.g. per-instance transform in slot 1, per-instance
    // colour in slot 2).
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

    // Perspective-correct at the pixel centre, or flat for an Int or UInt, as
    // WGSL has it unasked.
    template <typename T>
    T varying(const T& vertexValue)
    {
        return varying(vertexValue, defaultInterpolation(ValueTypeOf<T>::value));
    }

    // WGSL's @interpolate: varying(uv, Interpolation::linear()),
    // varying(normal, Interpolation::perspective(InterpolationSampling::
    // Centroid)), varying(id, Interpolation::flat()). An Int or UInt varying
    // takes only flat (asserted). Sample runs the fragment stage per sample,
    // which on Vulkan needs Device::supportsSampleRateShading.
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

    // A per-frame constant. Every value type crosses from the CPU, matrices of
    // every shape included - each column at a 16-byte stride, which every
    // backend reads alike (see UniformLayout.h) - except a Bool: MSL packs one
    // into a byte and an HLSL cbuffer gives it four. Send the flag as a float
    // and compare it, which is what the block already knows how to carry. The
    // boolean vectors go with it; the integer ones do not, since every language
    // packs an intN exactly where it packs a floatN.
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

    // A 2D texture sampled by the fragment expression. Returns the slot-indexed
    // handle sample() reads; bind the matching GPU::Texture at the same slot.
    Texture2D texture(TextureSampling sampling = {});

    // A cube texture, sampled with a Float3 direction rather than a Float2
    // coordinate - a sky, a reflection, anything looked up by where it points
    // rather than by where it is. Slots come from the same counter texture()
    // uses and the bind is the same call, so the only difference a caller sees
    // is the type of the handle and the width of what sample() takes. The
    // GPU::Texture bound at the slot has to have been created with
    // TextureDescriptor::cube.
    TextureCube cubeTexture(TextureSampling sampling = {});

    // The depth buffer of a render target, sampled at a Float2 coordinate for
    // the one float it holds. Slots come from the same counter as the two above;
    // what differs is the bind - RenderPass::setFragmentDepthTexture, given the
    // target rather than a texture - and that sample() gives back a Float.
    //
    // The target has to have been created with
    // TextureDescriptor::sampleableDepth, and the pass that wrote the depth has
    // to have ended and kept it. See TextureDepth2D.
    TextureDepth2D depthTexture(TextureSampling sampling = {});

    // A TwoDArray texture, and the whole depth plane of a TwoDArray target -
    // sampled with a layer beside the coordinate, bound with setFragmentTexture
    // and setFragmentDepthTexture. A sampling with TextureCompare::LessEqual
    // makes either depth form a shadow map, read with sampleCompare().
    Texture2DArray textureArray(TextureSampling sampling = {});
    TextureDepth2DArray depthTextureArray(TextureSampling sampling = {});

    // A ThreeD texture, a CubeArray texture, and the whole depth plane of a
    // Cube or a CubeArray target - read through TextureFunctions.h, bound
    // with setFragmentTexture and setFragmentDepthTexture.
    Texture3D texture3D(TextureSampling sampling = {});
    TextureCubeArray cubeTextureArray(TextureSampling sampling = {});
    TextureDepthCube depthCubeTexture(TextureSampling sampling = {});
    TextureDepthCubeArray depthCubeTextureArray(TextureSampling sampling = {});

    // The slot under all four, for the member walk.
    detail::TextureHandle textureOfKind(TextureKind kind,
                                        TextureSampling sampling = {});

    // A storage texture (StorageTextures.h), from the same slot counter:
    // builder.storageTexture<StorageTexture2D<TextureFormat::R32Uint,
    // StorageAccess::ReadWrite>>().
    template <typename Handle>
    Handle storageTexture()
    {
        auto handle = Handle {};
        static_cast<detail::TextureHandle&>(handle) =
            storageTextureOf(Handle::layout);
        return handle;
    }

    detail::TextureHandle storageTextureOf(const StorageTextureLayout& layout);

    // A sampler bound beside the textures (Samplers.h), from the same slot
    // counter: a plain one, a comparison one, and the slot under both.
    SamplerBinding sampler();
    ComparisonSamplerBinding comparisonSampler();
    detail::SamplerHandle samplerOf(bool comparison);

    // The fragment's window position: x and y in pixels from the top left of
    // the target, y down, at pixel centres (.5), z its depth and w 1 / clip w -
    // the same four numbers on every backend. Fragment stage only.
    Float4 fragmentCoordinate();

    // Which vertex and which instance of the draw the vertex stage is running.
    // Vertex stage only; carry one across with varying() for the fragment
    // stage. See the GPU README for what firstVertex, baseVertex and
    // firstInstance add on each backend.
    UInt vertexId();
    UInt instanceId();

    // Whether the primitive the fragment belongs to faces the viewer, by the
    // pipeline's RenderPipelineDescriptor::frontFace - the winding culling
    // judges by. Fragment stage only.
    Bool frontFacing();

    // Which sample of the pixel the fragment is shading. Reading it runs the
    // fragment stage once per sample rather than once per pixel - on every
    // backend, and on Vulkan only where the device has sampleRateShading.
    // Fragment stage only.
    UInt sampleIndex();

    // The samples of the pixel the primitive covers, one bit each, as the
    // rasterizer handed them in. Fragment stage only.
    UInt sampleMask();

    // The fragment's depth, replacing the one the rasterizer interpolated:
    // what the depth test compares and the depth attachment keeps. Meaningful
    // only in a pipeline with a depth attachment, and it costs the early depth
    // test. The value is clamped to 0..1 by the target, not here.
    void fragmentDepth(const Float& depth);

    // The samples the fragment writes, ANDed with the coverage the rasterizer
    // computed: a bit left clear keeps that sample's colour and depth as they
    // were. Meaningful only in a multisampled target.
    void fragmentSampleMask(const UInt& mask);

    // Compute kernel authoring. Declaring buffers assigns slots in call order
    // (inputs and outputs share one slot space, matching Metal's flat buffer
    // indices); threadId() is the 1D work-item index; write() records a kernel
    // output, which is what marks the built shader as compute.
    UInt threadId();

    // The 2D work item, for a kernel over a grid rather than a flat count -
    // which is what anything image-shaped is. Asking for this is what makes the
    // kernel a 2D one, and it is dispatched with ComputePass::dispatch(width,
    // height) accordingly; a kernel takes one work item, never two.
    ThreadPosition threadPosition();

    // The 3D work item, for a kernel over a volume. Asking for this fixes the
    // rank at 3D, and it is dispatched with ComputePass::dispatch(width,
    // height, depth).
    ThreadPosition3 threadPosition3();

    // The same work item as one value rather than a struct of components: a
    // UInt2 over a grid, a UInt3 over a volume. Asking for one fixes the rank
    // as threadPosition() and threadPosition3() do, so either spelling of a
    // rank sits beside the other in one kernel.
    UInt2 threadId2();
    UInt3 threadId3();

    // Where a thread sits inside its threadgroup, and which group it belongs
    // to - the pair every shared-memory algorithm indexes with: the local id
    // subscripts the shared tile, the group id decides which slice of the
    // problem the group owns. 1D forms beside threadId(), 2D and 3D siblings
    // beside threadPosition() and threadPosition3(); asking for one fixes the
    // dispatch rank exactly as the global ids do.
    UInt localId();

    ThreadPosition localPosition();

    ThreadPosition3 localPosition3();

    UInt groupId();

    ThreadPosition groupPosition();

    ThreadPosition3 groupPosition3();

    // Their whole-vector forms, beside threadId2() and threadId3(): a group
    // origin and a lane offset that add and swizzle as one value.
    UInt2 localId2();
    UInt3 localId3();
    UInt2 groupId2();
    UInt3 groupId3();

    // The implicit grid bound the dispatch supplied, readable in the body: the
    // very value the generated guard tests. A kernel that barriers has no such
    // guard - see barrier() - so this is what it bounds its own stores with.
    UInt gridCount();

    UInt gridWidth();

    UInt gridHeight();

    // The third extent, which only a 3D kernel has. gridWidth() and
    // gridHeight() serve a 3D kernel as they do a 2D one.
    UInt gridDepth();

    // The thread's flat index inside its group: x + y * width + z * width *
    // height of its local position, at any rank. WGSL's local_invocation_index.
    UInt localIndex();

    // How many groups the dispatch runs along each axis, 1 on the axes a
    // lower-rank kernel has no extent for. WGSL's num_workgroups.
    //
    // Metal and Vulkan read the dispatch itself, so an indirect dispatch gives
    // the counts in its arguments - on Metal at the kernel's rank, every kernel
    // input there having gid's width. D3D has no such system value under SM5,
    // so there it is the grid extent the dispatch supplied divided by the
    // group, rounded up - the same number for every direct dispatch, and for
    // an indirect one the groups the guard count covers rather than the groups
    // the arguments ran.
    UInt3 groupCount();

    // The thread's lane inside its SIMD group, and how many lanes a SIMD group
    // has: the group that simdSum and simdGroupIndex() are collective over.
    // Metal reads the hardware's ([[thread_index_in_simdgroup]],
    // [[threads_per_simdgroup]]); the other backends, which emulate SIMD groups
    // through threadgroup memory, give the flat local index modulo
    // simdGroupWidth and simdGroupWidth itself. The two agree on every Apple
    // GPU, whose SIMD groups are 32 wide.
    UInt simdLaneIndex();
    UInt simdGroupSize();

    // The threadgroup the kernel is dispatched in. Left unset, the stock shape
    // for the kernel's rank is used.
    void setThreadGroupShape(ThreadGroupShape shape);

    ThreadGroupShape threadGroupShape() const;

    // A threadgroup-shared array of count elements, its size a compile-time
    // constant in the emitted kernel. Size it against threadGroupShape(), which
    // is what the group the dispatch runs really is.
    template <typename T>
    Shared<T> shared(int count)
    {
        return {&graphData, graphData.addSharedArray(ValueTypeOf<T>::value, count)};
    }

    // A threadgroup-shared array of count atomic UInt or Int elements, which
    // the atomic operations below take as they take a buffer. Uninitialised on
    // every GPU backend, as a shared<T> is: write the elements, barrier(), then
    // count.
    template <typename T>
    SharedAtomic<T> sharedAtomic(int count)
    {
        return {&graphData,
                graphData.addSharedArray(ValueTypeOf<T>::value, count, true)};
    }

    // The threadgroup barrier: every thread of the group arrives before any
    // continues, and shared elements written before it are visible after.
    // Recording one removes the kernel's early-return bounds guard - a
    // barrier below a return some threads took is undefined on both backends,
    // so every thread runs the whole body and the kernel bounds its own
    // stores instead, typically with ifThen(id < gridCount(), ...).
    //
    // memory names what it orders beside gathering the group: the shared
    // arrays by default, the storage buffers, or both - see BarrierMemory.
    void barrier(BarrierMemory memory = BarrierMemory::Workgroup);

    // The barrier ordering the storage buffers the dispatch bound, WGSL's
    // storageBarrier(): what a thread of the group wrote to one before it is
    // visible to the rest of the group after. It reaches no other group.
    void storageBarrier();

    // shared[index], read by every thread of the group alike: WGSL's
    // workgroupUniformLoad, and a barrier, the read and a barrier elsewhere.
    // It is a barrier, so the group rule holds, and the index has to be the
    // same in every thread. What it hands back is uniform, which is what lets
    // a WGSL kernel branch or loop on it around a barrier.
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

    // The whole group's fold of what every thread contributed, handed back to
    // every thread. It barriers, so - like barrier() itself - every thread of
    // the group has to reach it or none of them.
    Float groupSum(const Float& value);
    Float groupMax(const Float& value);
    Float groupMin(const Float& value);

    UInt groupSum(const UInt& value);
    UInt groupMax(const UInt& value);
    UInt groupMin(const UInt& value);

    // The same three narrowed to one SIMD group. Every thread is handed the
    // fold of the simdWidth threads it shares a SIMD group with, so a group of
    // several SIMD groups leaves one of these holding several answers - one per
    // SIMD group - rather than one.
    //
    // On Metal that is a single instruction with no threadgroup memory and no
    // barrier, which is what a fold inside a per-tile loop wants. It is still
    // collective, and the backends with no wave intrinsic still reach it
    // through a scratch array between barriers, so the group rule holds: every
    // thread of the threadgroup reaches it or none does, and a kernel holding
    // one loses its bounds guard and bounds its own stores.
    //
    // **How many threads is a promise these three cannot keep on their own.**
    // The two emulated backends fold exactly simdWidth lanes, because that is
    // what the emitted tree walks. Metal folds the *hardware* SIMD group, since
    // that is what simd_sum is collective over - 32 on every Apple GPU, and
    // eight or sixteen on an Intel one, where the same call would fold a
    // quarter of what the arithmetic around it assumes. eacp requires the two
    // to agree and cannot check it until there is a pipeline, so
    // ComputeProgram::prepare compares the compiled kernel's
    // threadExecutionWidth against simdWidth and says so when they differ. A
    // kernel that wants to be right at any width wants groupSum/groupMax/
    // groupMin, which combine per-SIMD-group partials however many there were.
    //
    // **Uniform control flow, not just a uniform arrival.** Every thread of the
    // group must reach a fold *with the same branches taken*: loop(condition,
    // body) takes an ordinary per-thread Bool, so a fold inside a loop whose
    // condition some lanes leave earlier than others is divergent. The emulated
    // backends hang at the barrier inside the fold; Metal's intrinsic tolerates
    // it silently and folds only the lanes still running, which is worse -
    // correct-looking on the machine it was written on and a hang on the next
    // one. Hoist the condition to something uniform across the group, or bound
    // the loop by a uniform and guard the body's stores instead.
    Float simdSum(const Float& value);
    Float simdMax(const Float& value);
    Float simdMin(const Float& value);

    UInt simdSum(const UInt& value);
    UInt simdMax(const UInt& value);
    UInt simdMin(const UInt& value);

    // Which SIMD group of the threadgroup this thread is in, which is what
    // places the block of the output that SIMD group owns. They are numbered
    // from the flat local index, so a group of simdGroupWidth * n threads holds
    // SIMD groups 0 to n - 1.
    UInt simdGroupIndex();

    // An 8x8 fragment filled with one value - the zero an accumulator starts
    // from - or read from an 8x8 patch of a threadgroup tile or of a buffer.
    // Element (r, c) of the patch sits at offset + r * rowStride + c, and the
    // whole patch has to be inside the array: a fragment is loaded and stored
    // whole, and there is no per-element guard to put on one.
    //
    // Every thread of a SIMD group reaches these, and reaches them with the
    // same offset and the same stride. See SimdMatrix.
    SimdMatrix simdMatrix(float fill = 0.f);

    SimdMatrix simdMatrix(const Shared<Float>& tile,
                          const UInt& offset,
                          const UInt& rowStride);

    SimdMatrix simdMatrix(const InputBuffer& buffer,
                          const UInt& offset,
                          const UInt& rowStride);

    // An output is readable here as it is elementwise, which is what a product
    // accumulated across dispatches needs.
    SimdMatrix simdMatrix(const OutputBuffer& buffer,
                          const UInt& offset,
                          const UInt& rowStride);

    // The same 8x8 patch out of a buffer whose elements are packed sixteen-bit
    // values rather than floats - the layout a checkpoint ships a weight in,
    // read here with no widening pass and no threadgroup tile to widen into.
    //
    // The offset and the row stride count in those sixteen-bit elements, which
    // is the convention InputBuffer::readHalf and readBFloat16 already set: a
    // row of a bf16 weight matrix has the row stride its columns say, not half
    // of it. The patch still has to be inside the buffer and still has to be
    // the same on every lane.
    //
    // The fragment these hand back is an operand of multiplyAccumulate and
    // nothing else - it cannot be an accumulator and cannot be written back.
    //
    // Both build on every backend. Where the hardware has the instruction the
    // patch is one load and the product is one more; where it does not, each
    // lane widens the pair it holds and the fragment is the float pair the
    // fallback always was. Ask Device::supportsHalfSimdMatrix or
    // supportsBFloat16SimdMatrix *before* recording one to decide whether that
    // is worth having, and where it is not, build the kernel that stages a tile
    // instead - which of the two shapes a kernel is has to be settled while it
    // is built rather than branched on at dispatch, because staging carries
    // barriers and this does not. See ComputeProgram::fitsPackedSimdMatrix,
    // which is the narrower question of whether this one builds at all.
    SimdMatrix simdMatrixHalf(const InputBuffer& buffer,
                              const UInt& offset,
                              const UInt& rowStride);

    SimdMatrix simdMatrixBFloat16(const InputBuffer& buffer,
                                  const UInt& offset,
                                  const UInt& rowStride);

    // accumulator += left * right over the 8x8 fragments: the whole reason the
    // type exists, and one instruction on Metal.
    void multiplyAccumulate(const SimdMatrix& accumulator,
                            const SimdMatrix& left,
                            const SimdMatrix& right);

    // The fragment written back to an 8x8 patch, addressed the way the load
    // addresses one. Beside the element writes rather than named apart from
    // them: the extra argument already says which is meant.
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

    // The integer pair, taking slots from the same counter and binding through
    // the same two calls: what changes is that a read yields a UInt and a write
    // takes one.
    UIntInputBuffer uintInputBuffer();

    UIntOutputBuffer uintOutputBuffer();

    // The signed pair, WGSL's array<i32>, on the same terms.
    IntInputBuffer intInputBuffer();

    IntOutputBuffer intOutputBuffer();

    // The f16 pair, WGSL's array<f16>: two-byte elements read and written as
    // Half (see HalfInputBuffer for how each backend holds them).
    HalfInputBuffer halfInputBuffer();

    HalfOutputBuffer halfOutputBuffer();

    // A ray query's scene (RayQuery.h), on the next storage-buffer slot.
    AccelerationStructure accelerationStructure();

    // A buffer of a shader struct (ShaderStruct.h), WGSL's array<T>: the
    // read-only one readable from every stage, the read-write one a kernel's.
    // Declares T in the shader on first use.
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

    // A struct buffer whose struct `declare` adds to the graph: what the
    // member build walk adopts, where only a pointer to the declaring function
    // crosses from the typed member.
    detail::StructBufferHandle structBuffer(BufferAccess access,
                                            int (*declare)(ShaderGraph&));

    // A struct's zero value, every member zero.
    template <ShaderStructLike T>
    T structZero()
    {
        return detail::structZero<T>(graphData);
    }

    // Element `index` of a struct buffer written whole - every field takes
    // the value it had before any of them was stored - or one member of it,
    // a nested struct member whole.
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

    // A buffer of unsigned integers threads share. It takes a slot from the same
    // counter the others do, and binds exactly as an output does - what differs
    // is the element type, and that only the emitted declaration knows.
    AtomicBuffer atomicBuffer();

    // The signed one, WGSL's atomic<i32>, from the same counter and bound the
    // same way: Int elements, so atomicMax and atomicMin compare as signed.
    IntAtomicBuffer intAtomicBuffer();

    // Adds to one element and yields what it held *before* - so every thread
    // that adds one to the same counter gets a different number back, which is
    // how a kernel hands out slots of a shared array without the threads
    // agreeing on anything first.
    //
    // Relaxed ordering: this says the read-modify-write cannot be interleaved,
    // and nothing about how other memory either side of it is ordered. That is
    // all a counter needs and all this offers; a kernel that needs the second
    // thing needs a barrier, not a stronger atomic.
    //
    // The target is an AtomicBuffer, an IntAtomicBuffer or a SharedAtomic, and
    // the index and the value are handles or literals: both are literals in
    // the commonest call there is - one thread taking one ticket from one
    // shared counter - so refusing them would make the plainest use the
    // ugliest.
    template <AtomicStorage Target>
    AtomicValue<Target> atomicAdd(const Target& target,
                                  const AtomicIndex& index,
                                  const AtomicOperand<AtomicValue<Target>>& value)
    {
        return atomic(AtomicOperation::Add, target, index, value);
    }

    // The rest of WGSL's read-modify-writes, on the same terms: each yields
    // the element's value from before it. Max and Min compare as the element
    // type does - unsigned in an AtomicBuffer, signed in an IntAtomicBuffer.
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

    // Stores value where the element equals compare, and yields the element's
    // old value with whether it stored. Weak, as WGSL's is: it may fail when
    // the two are equal, so a loop retries on exchanged rather than on the
    // old value - see CompareExchangeResult.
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

    // A texture a kernel writes. It takes a slot from the same counter
    // texture() does, so a kernel reading one texture and writing another
    // binds them at distinct indices.
    WritableTexture2D writableTexture();

    void write(const OutputBuffer& buffer, const UInt& index, const Float& value);

    // The vector writes, laying a record of N floats down at index * N - the
    // layout InputBuffer::read2/3/4 reads back, and the one a CPU struct of N
    // floats already has. The index is in records rather than in floats, so a
    // kernel writing a struct of four never spells the stride itself.
    //
    // These lay the record down as N scalar stores; write2/write3/write4 below
    // lay the same bytes down as one. Both are here because the wide form is
    // not the trade it was once taken for: it reinterprets the address being
    // written rather than the binding - the same pointer cast read4 makes - so
    // an output written wide is still a run of floats and still bindable as a
    // per-instance vertex stream. These keep the callers that have them, and a
    // kernel bound by how fast it can issue stores reaches for the wide one.
    void write(const OutputBuffer& buffer, const UInt& index, const Float2& value);

    void write(const OutputBuffer& buffer, const UInt& index, const Float3& value);

    void write(const OutputBuffer& buffer, const UInt& index, const Float4& value);

    // The same record laid down as one store rather than as N. write4(out, i,
    // v) is elements 4i..4i+3, exactly the bytes InputBuffer::read4(i) reads
    // back, and on Metal it is one sixteen-byte instruction where the write()
    // above is four.
    //
    // Named rather than another write() overload because the value type cannot
    // tell the two apart: both take a Float4 at a record index and leave the
    // same thing in memory, so which store a kernel gets is something it has to
    // say rather than something to infer.
    //
    // The alignment contract is read4's, and for the same reason: the run is
    // written through a *packed* vector pointer, which wants four-byte
    // alignment and not sixteen, so any offset
    // Device::storageBufferOffsetAlignment allows a BufferRange to start at is
    // one these can write to. The index counts records, so the first element
    // written is index * N.
    void write2(const OutputBuffer& buffer, const UInt& index, const Float2& value);

    void write3(const OutputBuffer& buffer, const UInt& index, const Float3& value);

    void write4(const OutputBuffer& buffer, const UInt& index, const Float4& value);

    // Two values narrowed to fp16 and stored in the single float slot that
    // holds them both - the store InputBuffer::readHalf2 reads back, and the
    // index is in those slots rather than in halves for the same reason.
    //
    // Named rather than another write() overload because the value type does
    // not say it: a Float2 already means two consecutive floats here, and this
    // means one.
    void writeHalf2(const OutputBuffer& buffer,
                    const UInt& index,
                    const Float2& value);

    // The same store for bf16, which InputBuffer::readBFloat16x2 reads back at
    // the same index.
    void writeBFloat16x2(const OutputBuffer& buffer,
                         const UInt& index,
                         const Float2& value);

    // Four integers packed into the one float slot that holds them, which
    // InputBuffer::readInt8x4 and readUInt8x4 read back at the same index. The
    // value is an integer vector rather than a Float4 for the reason
    // packInt8x4 gives: the rounding is the caller's decision to make.
    void writeInt8x4(const OutputBuffer& buffer,
                     const UInt& index,
                     const Int4& value);

    void writeUInt8x4(const OutputBuffer& buffer,
                      const UInt& index,
                      const UInt4& value);

    // The wide packed stores, one per wide read: each packs its values into the
    // two or four words that hold them and lays those down through write2 or
    // write4, so the eight or sixteen bytes leave in one store wherever the
    // backend has one. The index counts records on exactly the terms the
    // matching read does - writeHalf4(out, i, v) is what readHalf4(i) reads
    // back - so a kernel that widens a row and narrows it again spells one
    // index.
    void writeHalf4(const OutputBuffer& buffer,
                    const UInt& index,
                    const Float4& value);

    void writeBFloat16x4(const OutputBuffer& buffer,
                         const UInt& index,
                         const Float4& value);

    // The byte ones take their values as integer vectors rather than as a
    // Float4Pair or a Float4Quad, which is what the reads hand back: the pair
    // and the quad are what eight and sixteen *widened* values arrive as, and
    // the rounding back down is the caller's decision to make, exactly as it is
    // for writeInt8x4. The parameters carry the read's own names, so what goes
    // out in .low goes in as low.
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

    // One element of an integer output, index or value spelled as a literal
    // where it is one.
    void write(const UIntOutputBuffer& buffer, const UInt& index, const UInt& value);

    void write(const UIntOutputBuffer& buffer, const UInt& index, unsigned value);

    void write(const UIntOutputBuffer& buffer, unsigned index, const UInt& value);

    void write(const UIntOutputBuffer& buffer, unsigned index, unsigned value);

    // The record writes, laying N integers down at index * N - the layout
    // UIntInputBuffer::read2/3/4 reads back. The index is in records rather
    // than in elements, on the terms the float ones set.
    void
        write(const UIntOutputBuffer& buffer, const UInt& index, const UInt2& value);

    void
        write(const UIntOutputBuffer& buffer, const UInt& index, const UInt3& value);

    void
        write(const UIntOutputBuffer& buffer, const UInt& index, const UInt4& value);

    // The same records laid down as one store, pairing with
    // UIntInputBuffer::read2/3/4 the way the float ones pair with InputBuffer's:
    // a packed_uintN pointer on Metal, the N subscripts on the other two, and
    // the same four-byte alignment a ranged bind already guarantees.
    void write2(const UIntOutputBuffer& buffer,
                const UInt& index,
                const UInt2& value);

    void write3(const UIntOutputBuffer& buffer,
                const UInt& index,
                const UInt3& value);

    void write4(const UIntOutputBuffer& buffer,
                const UInt& index,
                const UInt4& value);

    // The signed output's element and record writes, as the unsigned ones.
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

    // The f16 output's element and record writes: the index counts halves, or
    // records of two, three or four, which HalfInputBuffer::read2/3/4 reads
    // back at the same index. A literal is rounded to the nearest half.
    void write(const HalfOutputBuffer& buffer, const UInt& index, const Half& value);

    void write(const HalfOutputBuffer& buffer, const UInt& index, float value);

    void write(const HalfOutputBuffer& buffer, unsigned index, const Half& value);

    void
        write(const HalfOutputBuffer& buffer, const UInt& index, const Half2& value);

    void
        write(const HalfOutputBuffer& buffer, const UInt& index, const Half3& value);

    void
        write(const HalfOutputBuffer& buffer, const UInt& index, const Half4& value);

    // One element of an atomic buffer, set outright rather than added to. It
    // completes the trio - add, load, store - and it is what a kernel computing
    // a *dispatch size* needs: the threadgroup count an indirect dispatch reads
    // is a number arrived at, not a number accumulated.
    //
    // Ordinary Store underneath, because the buffer's own access is what decides
    // how it spells: only Metal needs anything, its atomic_uint having to be
    // stored through rather than assigned. A SharedAtomic is set the same way,
    // which is how a kernel zeroes its counters before the first barrier.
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

    // One element of a threadgroup-shared array. A single wide store whatever
    // the element type - the array never crosses the CPU boundary, so there
    // is no layout contract to keep and nothing to decompose.
    template <typename T>
    void write(const Shared<T>& array, const UInt& index, const T& value)
    {
        graphData.addSharedStore(array.slot, index.node, value.node);
    }

    // One texel of a kernel's output image. The coordinates are the pair a 2D
    // kernel already has in hand from threadPosition(), and the colour is the
    // four channels both backends store in one go.
    void write(const WritableTexture2D& texture,
               const UInt& x,
               const UInt& y,
               const Float4& color);

    // textureStore on a Write or ReadWrite storage texture: at a texel, at a
    // texel of a layer, at a texel of a volume.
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

    // Non-templated siblings of vertexInput()/uniform() keyed on a runtime
    // ValueType. The reflection-driven ShaderProgram visitor walks erased member
    // handles, so it needs to add a slot from a ValueType it carries rather than a
    // compile-time T. The returned handle is adopted by the declaring member.
    detail::ValueHandle addVertexInput(ValueType type);

    // Per-instance sibling of addVertexInput, keyed on a runtime ValueType for
    // the reflection-driven ShaderProgram path. Routes the input to the given
    // buffer slot with PerInstance step rate (see the templated instanceInput).
    detail::ValueHandle addInstanceInput(ValueType type, int bufferIndex);

    detail::ValueHandle addUniform(ValueType type);

    // A scalar literal usable in expressions (e.g. an ambient term).
    Float constant(float value);

    // Its f16 sibling, WGSL's 0.5h: the value rounded to the nearest half.
    Half halfConstant(float value);

    // Its boolean sibling, for a flag a shader sets and later tests. Spelled
    // apart from constant() rather than overloaded on it: an integer literal
    // converts to both float and bool, so one name would make constant(1)
    // ambiguous.
    Bool boolean(bool value);

    // And its integer one, for an index a shader starts from. Spelled apart for
    // the same reason: constant(1) would otherwise be ambiguous.
    Int integer(int value);

    // And its unsigned one, for the index or the mask a kernel starts from -
    // and for the handle a wholly literal uint2/3/4 needs to anchor its graph.
    UInt unsignedInteger(unsigned value);

    // WGSL's override: a Bool, Int, UInt, Float or Half constant whose value
    // the pipeline supplies (OverrideValues.h), read anywhere a value is, in
    // every stage. With a default the pipeline may leave it out; without one
    // it has to give it. The name is an identifier and keys the value; the id
    // each backend specialises by is the order of declaration. Declaring a
    // name again returns the same constant.
    //
    // Not a workgroup size and not an array length: a kernel's group shape and
    // a private array's size are C++ constants of the graph, fixed before any
    // pipeline exists.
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

    // A constant array, its size taken from the pack. Every element is an
    // ordinary value - a literal vector, or something built from a uniform -
    // and all of them are evaluated once at the top of the shader body, which
    // is why a mutable local cannot be one. See ConstantArray for what a
    // subscript of one costs and what bounds it.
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

    // A mutable local, initialised from a value or from a literal. This is what
    // makes a loop worth having: something the body can write that the code
    // after it reads. Its type follows the initialiser.
    //
    // A statement lands in the stage open while it is recorded: the fragment
    // function (or the kernel) by default, the vertex function inside
    // vertexStage(). A variable is read only by its own stage, so a fragment
    // one never feeds the position or a varying, and a vertex one reaches the
    // fragment through varying().
    // Constrained on the handle rather than on the float vocabulary, so the
    // flag a shader sets and later tests and the cell it walks a grid with are
    // variables on the same terms a colour is.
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

    // A matrix is a mutable local on the same terms - the orientation a shader
    // builds up over several steps before it goes through it - and it needs an
    // overload of its own for the reason it needs one everywhere here: it is
    // outside all three handle families, none of whose operators it has.
    template <typename T>
        requires(isMatrix(ValueTypeOf<T>::value))
    Var<T> var(const T& initialValue)
    {
        return {graphData, ValueTypeOf<T>::value, initialValue.node};
    }

    // A private array (see PrivateArray): privateArray<Float, 8>() has eight
    // zeroes, privateArray(a, b, c) the three values given, its type and size
    // taken from them. Declared where it is created, in the stage open then.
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

    // A struct variable (see Var<T> in ShaderStruct.h), initialised from a
    // value of the struct.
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

    // WGSL's var<private>: a kernel's variable, private array or struct
    // variable that every function it calls reads and assigns, as its body
    // does - the state a set of helpers shares without passing it along. Made
    // and initialised as var() and privateArray() make theirs, at the top of
    // define() outside every function, block and loop; a ShaderProgram has
    // none. GLSL, HLSL and WGSL declare it as a global, MSL in the kernel's
    // body, passing it to a function by reference. A function that touches
    // one is called as a statement.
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

    // The statements. Each body is a callable recording into a block of its
    // own, so what it declares is scoped to it in the emitted source exactly as
    // it is in the C++ lambda that wrote it.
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

    // The condition is a value built before the loop, and it is still re-tested
    // every iteration: what the emitter writes into the while header is the
    // expression, printed in place, not a name bound to it beforehand. That is
    // why a condition never becomes one of the emitter's shared locals - a loop
    // testing a value computed once before it started would never end.
    template <typename Body>
    void loop(const Bool& condition, Body&& body)
    {
        auto block = graphData.pushBlock(BlockRole::LoopBody);
        body();
        graphData.popBlock();

        graphData.addLoop(condition.node, block);
    }

    // The loop with WGSL's continuing block: `continuing` runs after the body
    // and after every continueLoop, before the condition is tested again, and
    // may end with breakLoopIf. A `for` loop is this with its update as the
    // continuing - see forLoop.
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

    // WGSL's for (init; condition; update) { body }, the counter declared with
    // var() beforehand: a continueLoop in the body still runs the update.
    template <typename Update, typename Body>
    void forLoop(const Bool& condition, Update&& update, Body&& body)
    {
        loop(condition, std::forward<Body>(body), std::forward<Update>(update));
    }

    void breakLoop();
    void continueLoop();

    // WGSL's break if: leaves the loop when `condition` holds. The last
    // statement of a continuing block and nowhere else; inside a body,
    // ifThen(condition, breakLoop) is the same thing.
    void breakLoopIf(const Bool& condition);

    // WGSL's switch: the selector's clause runs, the defaultCase's when no
    // label matches, nothing when there is no default; no clause falls
    // through. A breakLoop or continueLoop inside a clause leaves or continues
    // the enclosing loop, not the switch - the emitter carries the jump out
    // past the switch, since a C-family break there would only end the clause.
    //
    //     switchOn(mode,
    //              caseOf(0, [&] { colour = red; }),
    //              caseOf({1, 2}, [&] { colour = green; }),
    //              defaultCase([&] { colour = blue; }));
    //
    // The clauses may also come as a list built at runtime, recorded in its
    // order exactly as the same clauses written out:
    //
    //     auto cases = SwitchCases {};
    //     for (auto op = 0; op < opCount; ++op)
    //         cases.add(caseOf(op, [&, op] { run(op); }));
    //     switchOn(opcode, cases);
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

    // Leaves the function here. A kernel's invocation ends; a vertex or
    // fragment function returns its outputs - the position and varyings, or
    // the colour with its depth, mask and discardBelow test - as they
    // evaluate at this point, so a var those outputs read is the value
    // returned.
    void returnEarly();

    // A function's return of its result, from anywhere in its body (see
    // ShaderFunction.h). returnEarly() is a void function's.
    template <ShaderFunctionValue T>
    void returnEarly(const T& value)
    {
        graphData.addReturn(detail::functionValueNode(graphData, value));
    }

    // WGSL's fn, Signature its result and parameters: Float(Float, Float2).
    // `body` runs once, here, with a handle per parameter, and returns the
    // result; the function is emitted once per source and called through the
    // handle returned. See ShaderFunction.h.
    template <typename Signature, typename Body>
    ShaderFunction<Signature> function(const std::string& name, Body&& body)
    {
        return detail::FunctionDefinition<Signature>::define(graphData, name, body);
    }

    // The fragment writes nothing - neither colour nor depth. A statement, so
    // any number of them sit wherever the fragment's statements do; the
    // vertex stage and a kernel have none.
    void discard();

    // Records `body`'s statements - var, ifThen, loop and the two jumps - into
    // the vertex function, ahead of the position and the varyings, where
    // everything else goes to the fragment one. Expressions belong to no stage:
    // each function prints what its own outputs and statements reach. A vertex
    // texture read takes an explicit level (sampleLevel, sampleGrad, gather,
    // load, sampleCompareLevel, sample at a level); sample, sampleBias,
    // sampleCompare and dfdx/dfdy/fwidth need the fragment's derivatives and
    // are refused there.
    template <typename Body>
    void vertexStage(Body&& body)
    {
        graphData.beginVertexStage();
        body();
        graphData.endVertexStage();
    }

    void position(const Float4& clipPosition);

    // The colour written to the pass's first target; fragment(0, color).
    void fragment(const Float4& color);

    // The value written to colour target `target` (0 to maxColorAttachments -
    // 1) of a pass with several - beginMultiTargetPass's attachment of that
    // index - so one fragment fills a G-buffer's albedo, normal and id at once.
    // A Float to Float4 goes to a float or normalized attachment, an Int or
    // UInt vector to an integer one of that signedness. A target left
    // unwritten keeps what the pass loaded or cleared.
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
