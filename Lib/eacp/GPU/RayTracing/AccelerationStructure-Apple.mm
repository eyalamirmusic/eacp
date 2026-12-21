#import <Metal/Metal.h>

#include "AccelerationStructureRecorder.h"
#include "ComputeAccelerationStructure.h"

#include "../Device/Device.h"

#include <eacp/Core/ObjC/ObjC.h>

#include <algorithm>
#include <atomic>
#include <memory>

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

class InstanceBuffers
{
public:
    id<MTLBuffer> acquire(id<MTLCommandBuffer> commandBuffer, NSUInteger bytes)
    {
        auto* slot = freeSlot(commandBuffer.device, bytes);

        if (slot == nullptr)
            return nil;

        // The block retains the buffer until the command buffer completes.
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

} // namespace

struct BottomLevelAccelerationStructure::Native
{
    BottomLevelResources resources;
};

struct TopLevelAccelerationStructure::Native
{
    TopLevelResources resources;
};

Pimpl<BottomLevelAccelerationStructure::Native>
    BottomLevelAccelerationStructure::makeNative(
        Device& device,
        std::span<const RayTracingTriangles> geometry,
        AccelerationStructureUsage usage)
{
    auto native = Pimpl<Native> {};
    auto metalDevice = metalDeviceOf(device);

    if (metalDevice == nil || geometry.empty())
        return native;

    if (@available(macOS 12.0, iOS 15.0, *))
    {
        @autoreleasepool
        {
            native->resources.sized =
                makeSizedStructure(metalDevice, describeBottomLevel(geometry, usage));
        }
    }

    return native;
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

Pimpl<TopLevelAccelerationStructure::Native>
    TopLevelAccelerationStructure::makeNative(Device& device,
                                              int capacity,
                                              AccelerationStructureUsage usage)
{
    auto native = Pimpl<Native> {};
    auto metalDevice = metalDeviceOf(device);

    if (metalDevice == nil || capacity <= 0)
        return native;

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

            native->resources.sized = makeSizedStructure(metalDevice, descriptor);
        }
    }

    return native;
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

bool BottomLevelAccelerationStructure::recordNativeBuild(void* recording,
                                                         bool refit)
{
    auto commandBuffer = (__bridge id<MTLCommandBuffer>) recording;

    if (@available(macOS 12.0, iOS 15.0, *))
    {
        @autoreleasepool
        {
            auto descriptor = describeBottomLevel(geometry(), usage());
            encodeBuild(commandBuffer, impl->resources.sized, descriptor, refit);
        }
    }

    return true;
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

bool TopLevelAccelerationStructure::recordNativeBuild(
    void* recording,
    std::span<const AccelerationStructureInstance> instances,
    bool refit)
{
    auto commandBuffer = (__bridge id<MTLCommandBuffer>) recording;
    auto& resources = impl->resources;

    if (@available(macOS 12.0, iOS 15.0, *))
    {
        @autoreleasepool
        {
            auto bottoms = Vector<const BottomLevelAccelerationStructure*> {};

            if (refit)
                for (auto* bottom: referencedStructures())
                    bottoms.add(bottom);
            else
                bottoms = referencedBy(instances);

            auto entryBytes = sizeof(MTLAccelerationStructureUserIDInstanceDescriptor);
            auto slots = (NSUInteger) std::max(capacity(), 1);
            auto instanceBuffer =
                resources.instanceBuffers.acquire(commandBuffer, slots * entryBytes);

            if (instanceBuffer == nil)
                return false;

            writeInstances(instanceBuffer, instances, bottoms);

            auto bottomLevels = [NSMutableArray arrayWithCapacity:bottoms.size()];

            for (auto* bottom: bottoms)
                [bottomLevels addObject:metalStructureOf(bottom->nativeStructure())];

            auto descriptor = [MTLInstanceAccelerationStructureDescriptor descriptor];
            descriptor.instanceDescriptorType =
                MTLAccelerationStructureInstanceDescriptorTypeUserID;
            descriptor.instanceDescriptorBuffer = instanceBuffer;
            descriptor.instanceDescriptorStride = entryBytes;
            descriptor.instanceCount = instances.size();
            descriptor.instancedAccelerationStructures = bottomLevels;

            if (usage() == AccelerationStructureUsage::Refittable)
                descriptor.usage = MTLAccelerationStructureUsageRefit;

            encodeBuild(commandBuffer, resources.sized, descriptor, refit);
        }
    }

    return true;
}
} // namespace eacp::GPU
