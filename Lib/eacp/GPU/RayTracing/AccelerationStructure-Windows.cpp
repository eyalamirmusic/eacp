#include <eacp/Core/Utils/WinInclude.h>

#include "AccelerationStructureRecorder.h"
#include "ComputeAccelerationStructure.h"

#include "../Device/Device.h"
#include "../Windows/D3D12Types.h"

#include <eacp/Core/Utils/Logging.h>

#include <algorithm>
#include <cstring>
#include <optional>

// Windows/D3D12 backend: DXR 1.1 acceleration structures, traced by inline
// RayQuery objects (Shader Model 6.5) rather than a ray-tracing pipeline.
//
// A structure owns only its result buffer, a default-heap resource created in
// RAYTRACING_ACCELERATION_STRUCTURE (a state it never leaves), sized at
// construction from the prebuild info - for a top level, at its capacity, so
// every later build of fewer instances fits. Scratch memory is not owned: each
// build takes a default buffer of the size its prebuild info asks from the
// context's pool and hands it back at once, which keeps it until the
// recording's fence passes. Two builds in one recording therefore never share
// scratch, and a structure costs no memory between builds.
//
// A top level's instance descriptors are written into the recording's upload
// arena and built from in place: a copy per recording, released with it, so a
// build never overwrites the bytes a frame still in flight reads.
//
// A build is bracketed by two UAV barriers. The one before orders it after
// whatever earlier work in the recording wrote, or traced, what it reads and
// writes; the one after makes the result visible to the next build (a bottom
// level before the top level that places it) and to every later pass's ray
// query - and then by a dispatch of an empty kernel, which NVIDIA's driver needs
// before a draw sees the build (see dispatchEmptyKernel). Vertex and index
// buffers move to NON_PIXEL_SHADER_RESOURCE, the state a build reads its
// inputs in.

namespace eacp::GPU
{
namespace
{
constexpr UINT64 structureAlignment =
    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT;

UINT64 alignedSize(UINT64 bytes)
{
    return std::max<UINT64>((bytes + structureAlignment - 1)
                                & ~(structureAlignment - 1),
                            structureAlignment);
}

winrt::com_ptr<ID3D12Device5> rayTracingDevice(ID3D12Device* device)
{
    auto device5 = winrt::com_ptr<ID3D12Device5>();

    if (device != nullptr)
        device->QueryInterface(__uuidof(ID3D12Device5), device5.put_void());

    return device5;
}

// A UAV-capable default-heap buffer: a structure's result, created in the one
// state it lives in, or scratch, in COMMON and promoted by the build.
winrt::com_ptr<ID3D12Resource> makeUnorderedBuffer(ID3D12Device* device,
                                                   UINT64 bytes,
                                                   D3D12_RESOURCE_STATES state)
{
    D3D12_HEAP_PROPERTIES heap = {};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;

    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = alignedSize(bytes);
    desc.Height = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

    auto buffer = winrt::com_ptr<ID3D12Resource>();

    if (FAILED(device->CreateCommittedResource(&heap,
                                               D3D12_HEAP_FLAG_NONE,
                                               &desc,
                                               state,
                                               nullptr,
                                               __uuidof(ID3D12Resource),
                                               buffer.put_void())))
        return nullptr;

    return buffer;
}

D3D12BufferData* bufferDataOf(const BufferRange& range)
{
    if (range.buffer == nullptr)
        return nullptr;

    return static_cast<D3D12BufferData*>(range.buffer->nativeBuffer());
}

D3D12_GPU_VIRTUAL_ADDRESS addressOf(const BufferRange& range)
{
    auto* data = bufferDataOf(range);

    if (data == nullptr || data->resource == nullptr)
        return 0;

    return data->resource->GetGPUVirtualAddress() + (UINT64) range.offset;
}

// Without NO_DUPLICATE_ANYHIT_INVOCATION a non-opaque triangle may reach the
// candidate loop more than once, which Metal and Vulkan's never do.
D3D12_RAYTRACING_GEOMETRY_DESC geometryDescFor(const RayTracingTriangles& run)
{
    auto desc = D3D12_RAYTRACING_GEOMETRY_DESC {};
    desc.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
    desc.Flags = run.opaque
                     ? D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE
                     : D3D12_RAYTRACING_GEOMETRY_FLAG_NO_DUPLICATE_ANYHIT_INVOCATION;

    auto& triangles = desc.Triangles;
    triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
    triangles.VertexCount = (UINT) run.vertexCount;
    triangles.VertexBuffer.StartAddress = addressOf(run.vertices);
    triangles.VertexBuffer.StrideInBytes = (UINT64) run.vertexStride;

    if (run.indices.isValid())
    {
        triangles.IndexFormat = run.indexFormat == IndexFormat::UInt16
                                    ? DXGI_FORMAT_R16_UINT
                                    : DXGI_FORMAT_R32_UINT;
        triangles.IndexCount = (UINT) run.indexCount;
        triangles.IndexBuffer = addressOf(run.indices);
    }

    return desc;
}

Vector<D3D12_RAYTRACING_GEOMETRY_DESC>
    geometryDescsFor(std::span<const RayTracingTriangles> runs)
{
    auto descs = Vector<D3D12_RAYTRACING_GEOMETRY_DESC> {};

    for (const auto& run: runs)
        descs.add(geometryDescFor(run));

    return descs;
}

D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAGS
buildFlagsFor(AccelerationStructureUsage usage, bool refit)
{
    if (usage == AccelerationStructureUsage::Static)
        return D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;

    auto flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE;

    if (refit)
        flags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE;

    return flags;
}

D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS
bottomLevelInputs(const Vector<D3D12_RAYTRACING_GEOMETRY_DESC>& descs,
                  AccelerationStructureUsage usage,
                  bool refit)
{
    auto inputs = D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS {};
    inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
    inputs.Flags = buildFlagsFor(usage, refit);
    inputs.NumDescs = (UINT) descs.size();
    inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    inputs.pGeometryDescs = descs.data();
    return inputs;
}

D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS
topLevelInputs(int instanceCount,
               D3D12_GPU_VIRTUAL_ADDRESS instances,
               AccelerationStructureUsage usage,
               bool refit)
{
    auto inputs = D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS {};
    inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
    inputs.Flags = buildFlagsFor(usage, refit);
    inputs.NumDescs = (UINT) instanceCount;
    inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    inputs.InstanceDescs = instances;
    return inputs;
}

std::optional<D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO>
    prebuildInfo(ID3D12Device* device,
                 const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS& inputs)
{
    auto device5 = rayTracingDevice(device);

    if (device5 == nullptr)
        return std::nullopt;

    auto info = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO {};
    device5->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &info);

    if (info.ResultDataMaxSizeInBytes == 0)
        return std::nullopt;

    return info;
}

// Orders every UAV access - a build's reads and writes of its structures and
// its scratch, and a ray query's read of a structure - against the next.
void uavBarrier(ID3D12GraphicsCommandList* list)
{
    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    list->ResourceBarrier(1, &barrier);
}

// What makes a build finish before a draw on NVIDIA's driver. A pixel shader
// tracing a structure built earlier on the same list, after the UAV barrier
// (legacy or enhanced, global or on the structure), found it empty on an RTX
// 5070 Ti - while a dispatch in between, of any kernel, or the list ending
// there, made it whole, and WARP traced it either way. So every build is
// followed by a one-thread dispatch of a kernel that does nothing. No pass is
// open, and every pass binds its own root signature and pipeline, so the
// state it leaves is overwritten before anything reads it.
// RayQueryD3D12/aPixelShaderTracesTheFrameBuiltScene pins it.
void dispatchEmptyKernel(ID3D12GraphicsCommandList& list)
{
    auto& shared = getD3D12Shared();
    auto* kernel = shared.getEmptyKernel();

    if (kernel == nullptr)
        return;

    list.SetComputeRootSignature(shared.getComputeRootSignature());
    list.SetPipelineState(kernel);
    list.Dispatch(1, 1, 1);
}

void transitionInputs(CommandContext& commands,
                      std::span<const RayTracingTriangles> runs)
{
    auto transitionRange = [&](const BufferRange& range)
    {
        if (auto* data = bufferDataOf(range); data != nullptr)
            transitionForUse(
                commands, *data, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    };

    for (const auto& run: runs)
    {
        transitionRange(run.vertices);

        if (run.indices.isValid())
            transitionRange(run.indices);
    }
}

// A recording that is not a DXR 1.1 command list records nothing; a device
// whose supportsRayQueries() was true always gives one.
winrt::com_ptr<ID3D12GraphicsCommandList4> rayTracingList(CommandContext& commands)
{
    auto list = commands.list.try_as<ID3D12GraphicsCommandList4>();

    if (list == nullptr)
        LOG("D3D12: this command list cannot build acceleration structures "
            "(no ID3D12GraphicsCommandList4); build ignored");

    return list;
}

// Scratch for one build: a spare from the context's pool of default buffers,
// or a fresh one, handed back to the pool before the build is even recorded.
// The pool keeps it until this recording's fence passes, so nothing else is
// handed it while the build runs.
D3D12_GPU_VIRTUAL_ADDRESS takeScratch(CommandContext& commands, UINT64 bytes)
{
    auto& context = *commands.context;
    const auto flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    auto scratch = context.takeDefaultBuffer(alignedSize(bytes), flags);

    if (scratch == nullptr)
        scratch = makeUnorderedBuffer(
            context.getDevice(), bytes, D3D12_RESOURCE_STATE_COMMON);

    if (scratch == nullptr)
        return 0;

    const auto address = scratch->GetGPUVirtualAddress();
    const auto capacity = scratch->GetDesc().Width;
    context.recycleDefaultBuffer(std::move(scratch), capacity, flags);
    return address;
}

void recordStructureBuild(
    CommandContext& commands,
    ID3D12GraphicsCommandList4& list,
    ID3D12Resource& result,
    const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS& inputs,
    bool refit)
{
    const auto info = prebuildInfo(commands.context->getDevice(), inputs);

    if (!info)
        return;

    const auto scratch = takeScratch(commands,
                                     refit ? info->UpdateScratchDataSizeInBytes
                                           : info->ScratchDataSizeInBytes);

    if (scratch == 0)
    {
        LOG("D3D12: no scratch memory for an acceleration structure build; "
            "build ignored");
        return;
    }

    auto build = D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC {};
    build.Inputs = inputs;
    build.DestAccelerationStructureData = result.GetGPUVirtualAddress();
    build.ScratchAccelerationStructureData = scratch;

    if (refit)
        build.SourceAccelerationStructureData = build.DestAccelerationStructureData;

    uavBarrier(&list);
    list.BuildRaytracingAccelerationStructure(&build, 0, nullptr);
    uavBarrier(&list);
    dispatchEmptyKernel(list);
}

// Object to world, from eacp's column-major Mat4 into DXR's row-major 3x4.
// DXR's default winding is the one that makes eacp's convention hold - a
// triangle counter-clockwise in right-handed object space, seen from the ray
// origin, is front - so no TRIANGLE_FRONT_COUNTERCLOCKWISE flag: DXR counts
// clockwise in its left-handed view, and that flag reverses the answer
// (RayQueryD3D12/closestHitsReportWhatTheyHit checks both sides).
void writeInstance(D3D12_RAYTRACING_INSTANCE_DESC& desc,
                   const AccelerationStructureInstance& instance)
{
    for (auto row = 0; row < 3; ++row)
        for (auto column = 0; column < 4; ++column)
            desc.Transform[row][column] = instance.transform.at(column, row);

    desc.InstanceID = instance.id & 0xffffffu;
    desc.InstanceMask = instance.mask & 0xffu;
    desc.InstanceContributionToHitGroupIndex = 0;
    desc.Flags = D3D12_RAYTRACING_INSTANCE_FLAG_NONE;
    desc.AccelerationStructure = instance.geometry->gpuAddress();
}

// The result buffer both structures own, and its deferred release: a recording
// still open, or still on the GPU, may build or trace it.
struct StructureStorage
{
    StructureStorage(
        Device& device,
        const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS& inputs)
    {
        const auto noGeometry =
            inputs.Type == D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL
            && inputs.NumDescs == 0;

        if (noGeometry || !device.supportsRayQueries()
            || device.usesRayQueryFallback())
            return;

        context = &getD3D12Context(device);
        auto* d3dDevice = context->getDevice();

        if (const auto info = prebuildInfo(d3dDevice, inputs))
            result = makeUnorderedBuffer(
                d3dDevice,
                info->ResultDataMaxSizeInBytes,
                D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
    }

    ~StructureStorage()
    {
        if (context != nullptr)
            context->deferRelease(std::move(result));
    }

    StructureStorage(const StructureStorage&) = delete;
    StructureStorage& operator=(const StructureStorage&) = delete;

    std::uint64_t address() const
    {
        return result != nullptr ? result->GetGPUVirtualAddress() : 0;
    }

    D3D12Context* context = nullptr;
    winrt::com_ptr<ID3D12Resource> result;
};
} // namespace

struct BottomLevelAccelerationStructure::Native
{
    Native(Device& device,
           std::span<const RayTracingTriangles> geometry,
           AccelerationStructureUsage usage)
        : storage(device,
                  bottomLevelInputs(geometryDescsFor(geometry), usage, false))
    {
    }

    StructureStorage storage;
};

struct TopLevelAccelerationStructure::Native
{
    Native(Device& device, int capacity, AccelerationStructureUsage usage)
        : storage(device, topLevelInputs(std::max(capacity, 1), 0, usage, false))
    {
    }

    StructureStorage storage;
};

// Only geometry isValidGeometry accepts is asked about: the prebuild info of a
// run whose buffers are too short would describe nothing that can be built.
BottomLevelAccelerationStructure::BottomLevelAccelerationStructure(
    Device& device,
    std::span<const RayTracingTriangles> geometry,
    AccelerationStructureUsage usage)
    : structureUsage(usage)
    , impl(device,
           isValidGeometry(geometry) ? geometry
                                     : std::span<const RayTracingTriangles> {},
           usage)
{
    for (const auto& run: geometry)
        runs.add(run);

    adoptComputeFallback(device);
}

BottomLevelAccelerationStructure::BottomLevelAccelerationStructure(
    Device& device,
    std::initializer_list<RayTracingTriangles> geometry,
    AccelerationStructureUsage usage)
    : BottomLevelAccelerationStructure(
          device, std::span {geometry.begin(), geometry.size()}, usage)
{
}

BottomLevelAccelerationStructure::~BottomLevelAccelerationStructure() = default;

bool BottomLevelAccelerationStructure::isNativeValid() const
{
    return impl->storage.result != nullptr;
}

void* BottomLevelAccelerationStructure::nativeStructure() const
{
    return impl->storage.result.get();
}

std::uint64_t BottomLevelAccelerationStructure::gpuAddress() const
{
    return impl->storage.address();
}

TopLevelAccelerationStructure::TopLevelAccelerationStructure(
    Device& device, int capacity, AccelerationStructureUsage usage)
    : instanceCapacity(capacity)
    , structureUsage(usage)
    , impl(device, capacity, usage)
{
    adoptComputeFallback(device);
}

TopLevelAccelerationStructure::~TopLevelAccelerationStructure() = default;

bool TopLevelAccelerationStructure::isNativeValid() const
{
    return instanceCapacity > 0 && impl->storage.result != nullptr;
}

void* TopLevelAccelerationStructure::nativeStructure() const
{
    return impl->storage.result.get();
}

std::uint64_t TopLevelAccelerationStructure::gpuAddress() const
{
    return impl->storage.address();
}

void recordBuild(void* recording,
                 BottomLevelAccelerationStructure& structure,
                 bool refit)
{
    auto* commands = static_cast<CommandContext*>(recording);
    auto* result = static_cast<ID3D12Resource*>(structure.nativeStructure());

    if (commands == nullptr || result == nullptr)
        return;

    auto list = rayTracingList(*commands);

    if (list == nullptr)
        return;

    transitionInputs(*commands, structure.geometry());

    const auto descs = geometryDescsFor(structure.geometry());
    recordStructureBuild(*commands,
                         *list,
                         *result,
                         bottomLevelInputs(descs, structure.usage(), refit),
                         refit);
    structure.markBuilt();
}

void recordBuild(void* recording,
                 TopLevelAccelerationStructure& structure,
                 std::span<const AccelerationStructureInstance> instances,
                 bool refit)
{
    auto* commands = static_cast<CommandContext*>(recording);
    auto* result = static_cast<ID3D12Resource*>(structure.nativeStructure());

    if (commands == nullptr || result == nullptr)
        return;

    auto list = rayTracingList(*commands);

    if (list == nullptr)
        return;

    const auto count = (int) instances.size();
    auto descs = UploadRange {};

    if (count > 0)
    {
        descs = commands->context->allocateUpload(
            *commands, instances.size() * sizeof(D3D12_RAYTRACING_INSTANCE_DESC));

        if (!descs.isValid())
        {
            LOG("D3D12: no upload memory for a top-level acceleration "
                "structure's instances; build ignored");
            return;
        }

        for (auto index = 0; index < count; ++index)
        {
            auto desc = D3D12_RAYTRACING_INSTANCE_DESC {};
            writeInstance(desc, instances[(std::size_t) index]);
            std::memcpy(descs.mapped + index * sizeof(desc), &desc, sizeof(desc));
        }
    }

    recordStructureBuild(
        *commands,
        *list,
        *result,
        topLevelInputs(count, descs.address, structure.usage(), refit),
        refit);
    structure.noteBuild(instances, refit);
}
} // namespace eacp::GPU
