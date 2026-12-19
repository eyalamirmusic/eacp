#pragma once

#include "../Common/FencedPools.h"

#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Threads/Timer.h>
#include <eacp/Core/Utils/Containers.h>
#include <eacp/Core/Utils/ReleasableShared.h>
#include <eacp/Core/Utils/UniqueHandle-Windows.h>

#include <d3d12.h>
#include <dxgi1_4.h>

#include <winrt/base.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>

// D3D12Shared is one per process and immutable or free-threaded; D3D12Context
// is one per GPU::Device and single-threaded. Not part of GPU.h.

namespace eacp::GPU
{
class Device;
class D3D12Context;

// One recording in flight. Everything it holds is released together once
// fenceValue has passed.
struct CommandContext
{
    struct UploadChunk
    {
        winrt::com_ptr<ID3D12Resource> resource;
        std::uint8_t* mapped = nullptr;
        std::size_t capacity = 0;
        std::size_t used = 0;
    };

    // Only once the recording's fence has passed.
    void rewindUploads();

    winrt::com_ptr<ID3D12CommandAllocator> allocator;
    winrt::com_ptr<ID3D12GraphicsCommandList> list;
    Vector<winrt::com_ptr<ID3D12Resource>> transients;
    std::uint64_t fenceValue = 0;

    D3D12Context* context = nullptr;

    Vector<UploadChunk> uploads;
    int uploadCursor = 0;

    // Returned to their pools at submit, not released with the recording.
    Vector<int> stagingTaken;
    Vector<int> readbackTaken;

    // Oldest first; the last entry is the one still being filled.
    Vector<int> constantsTaken;

    // A buffer first touched under a new id is in COMMON and needs no barrier.
    std::uint64_t recordingId = 0;
};

// Valid until the recording it came from has completed on the GPU.
struct UploadRange
{
    bool isValid() const { return mapped != nullptr; }

    ID3D12Resource* resource = nullptr;
    std::uint8_t* mapped = nullptr;
    std::size_t offset = 0;
    D3D12_GPU_VIRTUAL_ADDRESS address = 0;
};

// A slot from before the heaps were rebuilt after device loss is ignored when
// freed.
struct DescriptorSlot
{
    UINT index = 0;
    std::uint64_t generation = 0;
    D3D12_CPU_DESCRIPTOR_HANDLE cpu = {};
    D3D12_GPU_DESCRIPTOR_HANDLE gpu = {};
};

// Spec-legal operations this adapter's driver fails at; the backend routes
// around each one that is set.
struct DriverQuirks
{
    bool noDepthResolve = false;
    bool noBoxedTextureCopy = false;

    // Device::supportsPerBindSamplers is false when set.
    bool samplerTablesIgnoreOffset = false;

    // Device::supportsRayQueries is false when set.
    bool rayQueriesIgnoreTMin = false;
};

bool isIntelAdapterWhoseDirect3D12LosesItsDevice(UINT vendorId, UINT deviceId);

// Created on first use by getD3D12Shared().
class D3D12Shared
{
public:
    explicit D3D12Shared(std::uint64_t firstGeneration);

    bool isValid() const { return device != nullptr; }

    ID3D12Device* getDevice() const { return device.get(); }

    const std::string& getAdapterName() const { return adapterName; }

    const DriverQuirks& getDriverQuirks() const { return quirks; }

    bool supportsRayQueries() const;

    // One per depth format; built on first use.
    struct DepthResolveShader
    {
        winrt::com_ptr<ID3D12RootSignature> rootSignature;
        winrt::com_ptr<ID3D12PipelineState> state;

        bool isValid() const { return state != nullptr; }
    };

    const DepthResolveShader& getDepthResolveShader(bool withStencil);

    // `kind`: 0 a 2D texture, 1 any arrayed kind including cubes, 2 a volume.
    ID3D12PipelineState* getMipShader(int kind);

    ID3D12PipelineState* getEmptyKernel();

    ID3D12RootSignature* getRenderRootSignature() const
    {
        return renderRootSignature.get();
    }
    ID3D12RootSignature* getComputeRootSignature() const
    {
        return computeRootSignature.get();
    }

    ID3D12CommandSignature* getDispatchSignature();

    ID3D12CommandSignature* getDrawSignature(bool indexed, UINT stride);

    // Bumped every time the device is rebuilt.
    std::uint64_t getGeneration() const { return generation; }

    // For threads other than the one driving device-loss recovery, which the
    // raw getters would race.
    winrt::com_ptr<ID3D12Device> deviceReference() const;
    winrt::com_ptr<ID3D12RootSignature> renderRootSignatureReference() const;

    // Resources created on the old device stay dead; their owners rebuild via
    // GPUView::onDeviceRestored.
    void recreateAfterDeviceLoss();

private:
    void createAll();
    void createDevice();
    void createRootSignatures();

    winrt::com_ptr<ID3D12Device> device;
    std::string adapterName;
    DriverQuirks quirks;
    winrt::com_ptr<ID3D12RootSignature> renderRootSignature;
    winrt::com_ptr<ID3D12RootSignature> computeRootSignature;
    winrt::com_ptr<ID3D12CommandSignature> dispatchSignature;
    std::map<std::pair<bool, UINT>, winrt::com_ptr<ID3D12CommandSignature>>
        drawSignatures;
    DepthResolveShader depthResolveShaders[2];
    winrt::com_ptr<ID3D12PipelineState> mipShaders[3];
    winrt::com_ptr<ID3D12PipelineState> emptyKernel;

    std::uint64_t generation = 1;
    mutable Threads::Mutex referenceLock;
};

D3D12Shared& getD3D12Shared();

// Each is built again on its next use. Main thread, with nothing left using
// either.
void releaseSharedGPUDevice();
void releaseD3D12Shared();

class D3D12Context
{
public:
    explicit D3D12Context(
        D3D12_COMMAND_LIST_TYPE type = D3D12_COMMAND_LIST_TYPE_DIRECT);
    ~D3D12Context();

    D3D12Context(const D3D12Context&) = delete;
    D3D12Context& operator=(const D3D12Context&) = delete;

    bool isValid() const { return queue != nullptr; }

    ID3D12Device* getDevice() const { return getD3D12Shared().getDevice(); }
    ID3D12RootSignature* getRenderRootSignature() const
    {
        return getD3D12Shared().getRenderRootSignature();
    }
    ID3D12RootSignature* getComputeRootSignature() const
    {
        return getD3D12Shared().getComputeRootSignature();
    }

    ID3D12CommandQueue* getQueue() const { return queue.get(); }

    ID3D12CommandSignature* getDispatchSignature()
    {
        return getD3D12Shared().getDispatchSignature();
    }

    ID3D12CommandSignature* getDrawSignature(bool indexed, UINT stride)
    {
        return getD3D12Shared().getDrawSignature(indexed, stride);
    }

    ID3D12DescriptorHeap* getTextureHeap() const
    {
        return textureDescriptors.heap.get();
    }
    ID3D12DescriptorHeap* getSamplerHeap() const
    {
        return samplerDescriptors.heap.get();
    }

    // For table slots a shader leaves unused.
    D3D12_GPU_DESCRIPTOR_HANDLE getNullTextureDescriptor() const
    {
        return nullTexture.gpu;
    }

    D3D12_GPU_DESCRIPTOR_HANDLE getNullTextureUAVDescriptor() const
    {
        return nullTextureUAV.gpu;
    }
    D3D12_GPU_DESCRIPTOR_HANDLE getNullSamplerDescriptor() const
    {
        return nullSampler.gpu;
    }

    // For a root CBV, SRV or UAV with nothing bound to its slot.
    D3D12_GPU_VIRTUAL_ADDRESS getUnboundReadBufferAddress();
    D3D12_GPU_VIRTUAL_ADDRESS getUnboundWriteBufferAddress();

    // Owned by the caller until handed back through submit() or discard().
    // Only from the thread that constructed the Device this context belongs to.
    CommandContext* acquire();

    // Set by Frame for as long as it is recording; null outside a frame.
    void setOpenRecording(CommandContext* commands) { openRecording = commands; }
    CommandContext* getOpenRecording() const { return openRecording; }

    // Returns the fence value that completes when the GPU finishes. Same thread
    // rule as acquire().
    std::uint64_t submit(CommandContext* commands);

    void discard(CommandContext* commands);

    std::uint64_t lastSubmitted() const { return lastSubmittedValue; }
    bool hasCompleted(std::uint64_t value) const;
    void waitFor(std::uint64_t value);
    void waitIdle();

    // Runs `done` on this context's thread, which must run an event loop; inline
    // if `value` has already passed.
    void notifyWhenCompleted(std::uint64_t value, Callback done);

    // Returns the address for a root CBV, or 0 on failure. Valid until the
    // recording's fence passes.
    D3D12_GPU_VIRTUAL_ADDRESS uploadConstants(CommandContext& commands,
                                              const void* data,
                                              std::size_t bytes);

    // The CPU writes through `mapped`; a copy sources from `resource` at
    // `offset`. Invalid on failure.
    UploadRange allocateUpload(CommandContext& commands, std::size_t bytes);

    // The caller parks the result on a recording.
    winrt::com_ptr<ID3D12Resource> makeUploadBuffer(const void* data,
                                                    std::size_t bytes);

    // Returned to the pool once `commands` completes; never park it in
    // transients. Null on failure.
    ID3D12Resource* acquireStagingBuffer(CommandContext& commands,
                                         std::size_t bytes);

    // On the same terms as acquireStagingBuffer.
    ID3D12Resource* acquireReadbackBuffer(CommandContext& commands,
                                          std::size_t bytes);

    // Holds stale contents when recycled, so only for a buffer about to be
    // filled. Hand it back through recycleDefaultBuffer.
    winrt::com_ptr<ID3D12Resource> takeDefaultBuffer(std::size_t bytes,
                                                     D3D12_RESOURCE_FLAGS flags);

    void recycleDefaultBuffer(winrt::com_ptr<ID3D12Resource> resource,
                              std::size_t capacity,
                              D3D12_RESOURCE_FLAGS flags);

    DescriptorSlot allocateTextureDescriptor();
    void freeTextureDescriptor(const DescriptorSlot& slot);
    DescriptorSlot allocateSamplerDescriptor();
    void freeSamplerDescriptor(const DescriptorSlot& slot);

    // Holds a reference until the GPU has finished all work submitted so far and
    // no recording is open.
    template <typename T>
    void deferRelease(winrt::com_ptr<T> object)
    {
        if (object == nullptr)
            return;

        deferReleaseUnknown(object.template as<IUnknown>());
    }

    // On this context's own thread, or on the Device driving recovery.
    void renewForNewDevice();

    // Device::shared() only.
    void followMainThread() { mainThreadOwned = true; }

private:
    struct DescriptorAllocator
    {
        winrt::com_ptr<ID3D12DescriptorHeap> heap;
        Vector<UINT> freeList;
        UINT next = 0;
        UINT capacity = 0;
        UINT descriptorSize = 0;
    };

    struct ConstantBuffer
    {
        winrt::com_ptr<ID3D12Resource> resource;
        std::byte* mapped = nullptr;
        D3D12_GPU_VIRTUAL_ADDRESS address = 0;
    };

    using ConstantPage = FencedPools::Page<ConstantBuffer>;

    using StagingBuffer = FencedPools::Slot<winrt::com_ptr<ID3D12Resource>>;

    void createAll();
    void createNullDescriptors();
    void releaseAll();
    DescriptorAllocator makeDescriptorAllocator(D3D12_DESCRIPTOR_HEAP_TYPE type,
                                                UINT capacity);
    DescriptorSlot allocateFrom(DescriptorAllocator& allocator);
    void freeFrom(DescriptorAllocator& allocator, const DescriptorSlot& slot);
    void returnRetiredDescriptors();
    std::uint64_t signal();

    CommandContext::UploadChunk* uploadRoomFor(CommandContext& commands,
                                               std::size_t bytes);

    void purgeRetired();
    void releaseRecycledBuffers();
    void pollCompletions();
    void deferReleaseUnknown(winrt::com_ptr<IUnknown> object);
    void reportFailedClose() const;

    void renewIfDeviceRecreated();

    void assertOwningThread() const;

    winrt::com_ptr<ID3D12Resource> makeHeapBuffer(D3D12_HEAP_TYPE type,
                                                  std::size_t bytes);

    ID3D12Resource* acquirePooled(Vector<StagingBuffer>& poolToUse,
                                  Vector<int>& taken,
                                  std::size_t bytes,
                                  D3D12_HEAP_TYPE heapType);

    // `freeAt` 0 frees the slots at once.
    void returnStaging(CommandContext& commands, std::uint64_t freeAt);
    void returnConstantPages(CommandContext& commands, std::uint64_t freeAt);

    ConstantPage* pageFor(CommandContext& commands, std::size_t bytes);

    D3D12_COMMAND_LIST_TYPE queueType = D3D12_COMMAND_LIST_TYPE_DIRECT;

    DWORD owningThreadId = 0;
    bool mainThreadOwned = false;

    winrt::com_ptr<ID3D12CommandQueue> queue;
    winrt::com_ptr<ID3D12Fence> fence;
    Windows::UniqueHandle fenceEvent;
    std::uint64_t nextFenceValue = 1;
    std::uint64_t lastSubmittedValue = 0;
    std::uint64_t recordingCounter = 0;

    std::uint64_t generation = 0;

    DescriptorAllocator textureDescriptors;
    DescriptorAllocator samplerDescriptors;

    DescriptorSlot nullTexture;
    DescriptorSlot nullTextureUAV;
    DescriptorSlot nullSampler;

    winrt::com_ptr<ID3D12Resource> unboundReadBuffer;
    winrt::com_ptr<ID3D12Resource> unboundWriteBuffer;

    OwnedVector<CommandContext> pool;
    Vector<CommandContext*> available;
    CommandContext* openRecording = nullptr;

    struct Retired
    {
        winrt::com_ptr<IUnknown> object;
        std::uint64_t fenceValue = 0;
        bool stamped = false;
    };

    Vector<Retired> retired;

    struct RetiredDescriptor
    {
        DescriptorAllocator* allocator = nullptr;
        UINT index = 0;
        std::uint64_t fenceValue = 0;
        bool stamped = false;
    };

    Vector<RetiredDescriptor> retiredDescriptors;

    struct PooledBuffer
    {
        winrt::com_ptr<ID3D12Resource> resource;
        std::size_t capacity = 0;
        D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE;
        std::uint64_t fenceValue = 0;
        bool stamped = false;
    };

    static constexpr std::size_t reusableBudget = 32 * 1024 * 1024;

    Vector<PooledBuffer> recycling;
    Vector<PooledBuffer> reusable;
    std::size_t reusableBytes = 0;

    Vector<StagingBuffer> staging;
    Vector<StagingBuffer> readback;

    Vector<ConstantPage> constantPages;

    struct PendingCompletion
    {
        std::uint64_t fenceValue = 0;
        Callback done;
    };

    static constexpr int completionPollHz = 240;

    Vector<PendingCompletion> pendingCompletions;
    std::optional<Threads::Timer> completionPoll;
};

// A buffer, texture or recording belongs to the context that made it and must
// not cross Devices.
D3D12Context& getD3D12Context(const Device& device);
} // namespace eacp::GPU
