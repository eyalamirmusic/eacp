#import <Metal/Metal.h>

#include "AccelerationStructureRecorder.h"
#include "ComputeAccelerationStructure.h"

#include "../Device/Device.h"

#include <eacp/Core/ObjC/ObjC.h>
#include <eacp/Core/Threads/Mutex.h>

#include <algorithm>
#include <atomic>
#include <memory>
#include <unordered_map>

// Metal's acceleration structures. Each structure owns its scratch buffer,
// sized at creation for the larger of a build and a refit, so recording one is
// an acceleration-structure encoder and nothing else. Every resource here is
// tracked, which is what orders a build after the copies that wrote its
// inputs, a top-level build after the bottom-level ones it references in the
// same command buffer, and a pass that traces after both.
//
// A top-level structure's instance descriptors are written by the CPU when the
// build is recorded, into a buffer of its own that the GPU reads when the
// build runs. Those buffers are a small pool: one is taken for each build or
// refit and handed back by the command buffer's completion handler, so bytes
// a frame still in flight reads are never overwritten. Steady state is one
// buffer per frame in flight. A recording that is never committed keeps its
// buffer, which costs one more allocation and nothing else.

namespace eacp::GPU
{
namespace
{
using MetalStructure = ObjC::Ptr<NSObject<MTLAccelerationStructure>>;
using MetalBuffer = ObjC::Ptr<NSObject<MTLBuffer>>;

id<MTLDevice> metalDeviceOf(Device& device)
{
    if (!device.supportsRayQueries() || device.usesRayQueryFallback())
        return nil;

    return (__bridge id<MTLDevice>) device.nativeDevice();
}

API_AVAILABLE(macos(12.0), ios(15.0))
MTLAccelerationStructureTriangleGeometryDescriptor*
    describeRun(const RayTracingTriangles& run)
{
    auto geometry = [MTLAccelerationStructureTriangleGeometryDescriptor descriptor];
    auto indexed = run.indices.isValid();

    geometry.vertexBuffer = (__bridge id<MTLBuffer>) run.vertices.buffer->nativeBuffer();
    geometry.vertexBufferOffset = (NSUInteger) run.vertices.offset;
    geometry.vertexStride = (NSUInteger) run.vertexStride;
    geometry.opaque = run.opaque ? YES : NO;

    if (indexed)
    {
        geometry.indexBuffer =
            (__bridge id<MTLBuffer>) run.indices.buffer->nativeBuffer();
        geometry.indexBufferOffset = (NSUInteger) run.indices.offset;
        geometry.indexType = run.indexFormat == IndexFormat::UInt16
                                 ? MTLIndexTypeUInt16
                                 : MTLIndexTypeUInt32;
    }

    geometry.triangleCount =
        (NSUInteger) ((indexed ? run.indexCount : run.vertexCount) / 3);

    return geometry;
}

API_AVAILABLE(macos(12.0), ios(15.0))
MTLPrimitiveAccelerationStructureDescriptor*
    describeBottomLevel(std::span<const RayTracingTriangles> runs,
                        AccelerationStructureUsage usage)
{
    auto geometries = [NSMutableArray arrayWithCapacity:runs.size()];

    for (const auto& run: runs)
        [geometries addObject:describeRun(run)];

    auto descriptor = [MTLPrimitiveAccelerationStructureDescriptor descriptor];
    descriptor.geometryDescriptors = geometries;

    if (usage == AccelerationStructureUsage::Refittable)
        descriptor.usage = MTLAccelerationStructureUsageRefit;

    return descriptor;
}

id<MTLAccelerationStructure> metalStructureOf(const void* native)
{
    return (__bridge id<MTLAccelerationStructure>) const_cast<void*>(native);
}

// The structure and its scratch, sized by the device for descriptor.
struct SizedStructure
{
    MetalStructure structure;
    MetalBuffer scratch;
};

API_AVAILABLE(macos(12.0), ios(15.0))
SizedStructure makeSizedStructure(id<MTLDevice> device,
                                  MTLAccelerationStructureDescriptor* descriptor)
{
    auto sized = SizedStructure {};
    auto sizes = [device accelerationStructureSizesWithDescriptor:descriptor];
    auto scratchBytes =
        std::max(sizes.buildScratchBufferSize, sizes.refitScratchBufferSize);

    sized.structure = (NSObject<MTLAccelerationStructure>*) [device
        newAccelerationStructureWithSize:sizes.accelerationStructureSize];
    sized.scratch = (NSObject<MTLBuffer>*) [device
        newBufferWithLength:std::max<NSUInteger>(scratchBytes, 16)
                    options:MTLResourceStorageModePrivate];

    if (sized.structure.get() == nil || sized.scratch.get() == nil)
        return {};

    return sized;
}

API_AVAILABLE(macos(12.0), ios(15.0))
void encodeBuild(id<MTLCommandBuffer> commandBuffer,
                 SizedStructure& sized,
                 MTLAccelerationStructureDescriptor* descriptor,
                 bool refit)
{
    auto encoder = [commandBuffer accelerationStructureCommandEncoder];
    auto structure = sized.structure.get();
    auto scratch = sized.scratch.get();

    if (refit)
        [encoder refitAccelerationStructure:structure
                                 descriptor:descriptor
                                destination:structure
                              scratchBuffer:scratch
                        scratchBufferOffset:0];
    else
        [encoder buildAccelerationStructure:structure
                                 descriptor:descriptor
                              scratchBuffer:scratch
                        scratchBufferOffset:0];

    [encoder endEncoding];
}

MTLPackedFloat4x3 packedTransformOf(const Maths::Mat4& transform)
{
    auto packed = MTLPackedFloat4x3 {};

    for (auto column = 0; column < 4; ++column)
        for (auto row = 0; row < 3; ++row)
            packed.columns[column].elements[row] = transform.at(column, row);

    return packed;
}

// The pool of instance-descriptor buffers described at the top of the file.
class InstanceBuffers
{
public:
    id<MTLBuffer> acquire(id<MTLCommandBuffer> commandBuffer, NSUInteger bytes)
    {
        auto* slot = freeSlot(commandBuffer.device, bytes);

        if (slot == nullptr)
            return nil;

        // The block holds the buffer as well as the flag, so a structure
        // destroyed while its build is queued leaves the GPU a live buffer.
        slot->inFlight->store(true);
        auto inFlight = slot->inFlight;
        id<MTLBuffer> buffer = slot->buffer.get();
        [commandBuffer addCompletedHandler:^(id<MTLCommandBuffer>) {
          (void) buffer;
          inFlight->store(false);
        }];

        return slot->buffer.get();
    }

private:
    struct Slot
    {
        MetalBuffer buffer;
        std::shared_ptr<std::atomic<bool>> inFlight;
    };

    Slot* freeSlot(id<MTLDevice> device, NSUInteger bytes)
    {
        for (auto& slot: slots)
        {
            if (!slot.inFlight->load())
                return &slot;
        }

        auto buffer = (NSObject<MTLBuffer>*) [device
            newBufferWithLength:bytes
                        options:MTLResourceStorageModeShared
                                | MTLResourceCPUCacheModeWriteCombined];

        if (buffer == nil)
            return nullptr;

        slots.add({MetalBuffer {buffer}, std::make_shared<std::atomic<bool>>(false)});
        return &slots.back();
    }

    Vector<Slot> slots;
};

struct BottomLevelResources
{
    SizedStructure sized;
};

struct TopLevelResources
{
    SizedStructure sized;
    InstanceBuffers instanceBuffers;
};

// recordBuild is a free function and the structures' Native is private, so
// each valid structure registers its resources here while it lives: what the
// recorder needs beyond nativeStructure() - the scratch and the instance
// buffers - is found by the structure's address, which is stable because
// neither class can be copied or moved.
template <typename Structure, typename Resources>
class ResourceRegistry
{
public:
    void add(const Structure& structure, Resources& resources)
    {
        auto lock = Threads::ScopedLock {mutex};
        entries[&structure] = &resources;
    }

    void remove(const Structure& structure)
    {
        auto lock = Threads::ScopedLock {mutex};
        entries.erase(&structure);
    }

    Resources* find(const Structure& structure)
    {
        auto lock = Threads::ScopedLock {mutex};
        auto found = entries.find(&structure);
        return found == entries.end() ? nullptr : found->second;
    }

private:
    Threads::Mutex mutex;
    std::unordered_map<const Structure*, Resources*> entries;
};

// Never destroyed, so a structure that outlives static destruction still finds
// its registry.
auto& bottomLevels()
{
    static auto* registry =
        new ResourceRegistry<BottomLevelAccelerationStructure, BottomLevelResources>;
    return *registry;
}

auto& topLevels()
{
    static auto* registry =
        new ResourceRegistry<TopLevelAccelerationStructure, TopLevelResources>;
    return *registry;
}
} // namespace

struct BottomLevelAccelerationStructure::Native
{
    BottomLevelResources resources;
};

struct TopLevelAccelerationStructure::Native
{
    TopLevelResources resources;
};

BottomLevelAccelerationStructure::BottomLevelAccelerationStructure(
    Device& device,
    std::span<const RayTracingTriangles> geometry,
    AccelerationStructureUsage usage)
    : structureUsage(usage)
{
    for (const auto& run: geometry)
        runs.add(run);

    adoptComputeFallback(device);
    auto metalDevice = metalDeviceOf(device);

    if (metalDevice == nil || !isValidGeometry(geometry))
        return;

    if (@available(macOS 12.0, iOS 15.0, *))
    {
        @autoreleasepool
        {
            impl->resources.sized =
                makeSizedStructure(metalDevice, describeBottomLevel(geometry, usage));
        }
    }

    if (isNativeValid())
        bottomLevels().add(*this, impl->resources);
}

BottomLevelAccelerationStructure::BottomLevelAccelerationStructure(
    Device& device,
    std::initializer_list<RayTracingTriangles> geometry,
    AccelerationStructureUsage usage)
    : BottomLevelAccelerationStructure(
          device, std::span {geometry.begin(), geometry.size()}, usage)
{
}

BottomLevelAccelerationStructure::~BottomLevelAccelerationStructure()
{
    bottomLevels().remove(*this);
}

bool BottomLevelAccelerationStructure::isNativeValid() const
{
    return nativeStructure() != nullptr;
}

void* BottomLevelAccelerationStructure::nativeStructure() const
{
    return (__bridge void*) const_cast<Native&>(*impl).resources.sized.structure.get();
}

std::uint64_t BottomLevelAccelerationStructure::gpuAddress() const
{
    return 0;
}

TopLevelAccelerationStructure::TopLevelAccelerationStructure(
    Device& device, int capacity, AccelerationStructureUsage usage)
    : instanceCapacity(capacity)
    , structureUsage(usage)
{
    adoptComputeFallback(device);
    auto metalDevice = metalDeviceOf(device);

    if (metalDevice == nil || capacity <= 0)
        return;

    if (@available(macOS 12.0, iOS 15.0, *))
    {
        @autoreleasepool
        {
            auto descriptor = [MTLInstanceAccelerationStructureDescriptor descriptor];
            descriptor.instanceCount = (NSUInteger) capacity;
            descriptor.instanceDescriptorType =
                MTLAccelerationStructureInstanceDescriptorTypeUserID;

            if (usage == AccelerationStructureUsage::Refittable)
                descriptor.usage = MTLAccelerationStructureUsageRefit;

            impl->resources.sized = makeSizedStructure(metalDevice, descriptor);
        }
    }

    if (isNativeValid())
        topLevels().add(*this, impl->resources);
}

TopLevelAccelerationStructure::~TopLevelAccelerationStructure()
{
    topLevels().remove(*this);
}

bool TopLevelAccelerationStructure::isNativeValid() const
{
    return nativeStructure() != nullptr;
}

void* TopLevelAccelerationStructure::nativeStructure() const
{
    return (__bridge void*) const_cast<Native&>(*impl).resources.sized.structure.get();
}

std::uint64_t TopLevelAccelerationStructure::gpuAddress() const
{
    return 0;
}

void recordBuild(void* recording,
                 BottomLevelAccelerationStructure& structure,
                 bool refit)
{
    auto commandBuffer = (__bridge id<MTLCommandBuffer>) recording;
    auto* native = bottomLevels().find(structure);

    if (commandBuffer == nil || native == nullptr)
        return;

    if (@available(macOS 12.0, iOS 15.0, *))
    {
        @autoreleasepool
        {
            auto descriptor =
                describeBottomLevel(structure.geometry(), structure.usage());
            encodeBuild(commandBuffer, native->sized, descriptor, refit);
        }
    }

    structure.markBuilt();
}

namespace
{
// The bottom-level structures instances reference, each once, in the order
// they first appear: the order TopLevelAccelerationStructure::noteBuild keeps,
// worked out here before it runs so the descriptors can index it.
Vector<const BottomLevelAccelerationStructure*>
    referencedBy(std::span<const AccelerationStructureInstance> instances)
{
    auto referenced = Vector<const BottomLevelAccelerationStructure*> {};

    for (const auto& instance: instances)
    {
        if (std::ranges::find(referenced, instance.geometry) == referenced.end())
            referenced.add(instance.geometry);
    }

    return referenced;
}

API_AVAILABLE(macos(12.0), ios(15.0))
void writeInstances(id<MTLBuffer> buffer,
                    std::span<const AccelerationStructureInstance> instances,
                    const Vector<const BottomLevelAccelerationStructure*>& referenced)
{
    auto* descriptors =
        (MTLAccelerationStructureUserIDInstanceDescriptor*) buffer.contents;

    for (auto index = 0; index < (int) instances.size(); ++index)
    {
        const auto& instance = instances[(std::size_t) index];
        auto place = std::ranges::find(referenced, instance.geometry);
        auto& descriptor = descriptors[index];

        descriptor = {};
        descriptor.transformationMatrix = packedTransformOf(instance.transform);
        descriptor.options = MTLAccelerationStructureInstanceOptionNone;
        descriptor.mask = instance.mask & 0xffu;
        descriptor.intersectionFunctionTableOffset = 0;
        descriptor.accelerationStructureIndex =
            (std::uint32_t) (place - referenced.begin());
        descriptor.userID = instance.id & 0xffffffu;
    }
}
} // namespace

void recordBuild(void* recording,
                 TopLevelAccelerationStructure& structure,
                 std::span<const AccelerationStructureInstance> instances,
                 bool refit)
{
    auto commandBuffer = (__bridge id<MTLCommandBuffer>) recording;
    auto* native = topLevels().find(structure);

    if (commandBuffer == nil || native == nullptr)
        return;

    if (@available(macOS 12.0, iOS 15.0, *))
    {
        @autoreleasepool
        {
            auto referenced = Vector<const BottomLevelAccelerationStructure*> {};

            if (refit)
                for (auto* bottom: structure.referencedStructures())
                    referenced.add(bottom);
            else
                referenced = referencedBy(instances);

            auto entryBytes = sizeof(MTLAccelerationStructureUserIDInstanceDescriptor);
            auto capacity = (NSUInteger) std::max(structure.capacity(), 1);
            auto instanceBuffer =
                native->instanceBuffers.acquire(commandBuffer, capacity * entryBytes);

            if (instanceBuffer == nil)
                return;

            writeInstances(instanceBuffer, instances, referenced);

            auto bottomLevels = [NSMutableArray arrayWithCapacity:referenced.size()];

            for (auto* bottom: referenced)
                [bottomLevels addObject:metalStructureOf(bottom->nativeStructure())];

            auto descriptor = [MTLInstanceAccelerationStructureDescriptor descriptor];
            descriptor.instanceDescriptorType =
                MTLAccelerationStructureInstanceDescriptorTypeUserID;
            descriptor.instanceDescriptorBuffer = instanceBuffer;
            descriptor.instanceDescriptorStride = entryBytes;
            descriptor.instanceCount = instances.size();
            descriptor.instancedAccelerationStructures = bottomLevels;

            if (structure.usage() == AccelerationStructureUsage::Refittable)
                descriptor.usage = MTLAccelerationStructureUsageRefit;

            encodeBuild(commandBuffer, native->sized, descriptor, refit);
        }
    }

    structure.noteBuild(instances, refit);
}
} // namespace eacp::GPU
