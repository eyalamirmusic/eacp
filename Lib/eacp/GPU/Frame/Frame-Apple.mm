#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

#include "Frame.h"

#include "../CommandBuffer/CopyPlan.h"
#include "../Device/Device.h"
#include "../Device/MetalErrors-Apple.h"
#include "../Timing/PassSamples-Apple.h"
#include "FramesInFlight-Apple.h"

#include <eacp/Core/ObjC/ObjC.h>
#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Utils/Logging.h>

#include <functional>

namespace eacp::GPU
{
namespace
{
bool hasStencilPlane(MTLPixelFormat format)
{
    return format == MTLPixelFormatDepth32Float_Stencil8;
}

struct AttachmentImage
{
    id<MTLTexture> texture = nil;
    NSUInteger level = 0;
    NSUInteger slice = 0;
    NSUInteger depthPlane = 0;
};

AttachmentImage attachmentImage(id<MTLTexture> texture,
                                int level,
                                int slice,
                                int layerCount)
{
    auto image = AttachmentImage {texture};

    if (texture == nil)
        return image;

    if (layerCount > 1 && texture.textureType != MTLTextureType3D)
    {
        image.texture = [texture
            newTextureViewWithPixelFormat:texture.pixelFormat
                              textureType:MTLTextureType2DArray
                                   levels:NSMakeRange((NSUInteger) level, 1)
                                   slices:NSMakeRange((NSUInteger) slice,
                                                      (NSUInteger) layerCount)];
        [image.texture autorelease];
        return image;
    }

    image.level = (NSUInteger) level;

    if (texture.textureType == MTLTextureType3D)
        image.depthPlane = (NSUInteger) slice;
    else
        image.slice = (NSUInteger) slice;

    return image;
}

void point(MTLRenderPassAttachmentDescriptor* attachment, const AttachmentImage& image)
{
    attachment.texture = image.texture;
    attachment.level = image.level;
    attachment.slice = image.slice;
    attachment.depthPlane = image.depthPlane;
}

// `resolved` is null unless the target is multisampled.
void attachDepthStencil(MTLRenderPassDescriptor* passDescriptor,
                        id<MTLTexture> depth,
                        id<MTLTexture> resolved,
                        float clearDepth,
                        unsigned char clearStencil,
                        DepthAction action,
                        const ColorTarget& at = {})
{
    const auto image = attachmentImage(depth, at.level, at.slice, at.layerCount);

    const auto load =
        action == DepthAction::Resume ? MTLLoadActionLoad : MTLLoadActionClear;

    const auto store = action == DepthAction::Clear ? MTLStoreActionDontCare
                                                    : MTLStoreActionStore;

    auto depthAttachment = passDescriptor.depthAttachment;
    point(depthAttachment, image);
    depthAttachment.loadAction = load;
    depthAttachment.storeAction = store;
    depthAttachment.clearDepth = (double) clearDepth;

    if (resolved != nil)
    {
        depthAttachment.resolveTexture = resolved;

        depthAttachment.depthResolveFilter =
            MTLMultisampleDepthResolveFilterSample0;

        depthAttachment.storeAction =
            store == MTLStoreActionStore ? MTLStoreActionStoreAndMultisampleResolve
                                         : MTLStoreActionMultisampleResolve;
    }

    if (! hasStencilPlane(depth.pixelFormat))
        return;

    auto stencilAttachment = passDescriptor.stencilAttachment;
    point(stencilAttachment, image);
    stencilAttachment.loadAction = load;
    stencilAttachment.storeAction = store;
    stencilAttachment.clearStencil = (uint32_t) clearStencil;
}
void attachColor(MTLRenderPassColorAttachmentDescriptor* attachment,
                 const ColorTarget& target)
{
    auto texture = (__bridge id<MTLTexture>) target.texture->nativeTexture();

    if (auto multisample =
            (__bridge id<MTLTexture>) target.texture->nativeMultisampleTexture())
    {
        attachment.texture = multisample;
        attachment.resolveTexture = texture;
        attachment.storeAction = MTLStoreActionStoreAndMultisampleResolve;
    }
    else
    {
        point(attachment,
              attachmentImage(texture, target.level, target.slice, target.layerCount));
        attachment.storeAction = MTLStoreActionStore;
    }

    attachment.loadAction = target.clear ? MTLLoadActionClear : MTLLoadActionLoad;

    const auto& color = target.clearColor;
    attachment.clearColor = MTLClearColorMake(color.r, color.g, color.b, color.a);
}

// The command buffers of one Frame that does not wait. Reports once, and deletes
// itself, when the frame has ended and every buffer is done.
class UnwaitedWork
{
public:
    explicit UnwaitedWork(const std::function<void(bool)>& onCompletedToUse)
    {
        auto lock = Threads::ScopedLock {sharedMutex()};
        onCompleted = onCompletedToUse;
    }

    // Before `buffer` is committed.
    void add(id<MTLCommandBuffer> buffer)
    {
        {
            auto lock = Threads::ScopedLock {sharedMutex()};
            ++unfinished;
        }

        auto* work = this;

        [buffer addCompletedHandler:^(id<MTLCommandBuffer> finished) {
          work->partFinished(finished.status == MTLCommandBufferStatusCompleted);
        }];
    }

    void frameEnded(bool succeeded) { partFinished(succeeded); }

private:
    ~UnwaitedWork() = default;

    // Never destroyed: a buffer can finish while the process exits.
    static Threads::Mutex& sharedMutex()
    {
        static auto& mutex = *new Threads::Mutex;
        return mutex;
    }

    void partFinished(bool succeeded)
    {
        auto isLast = false;
        auto allSucceeded = false;

        {
            auto lock = Threads::ScopedLock {sharedMutex()};
            failed = failed || !succeeded;
            allSucceeded = !failed;
            isLast = --unfinished == 0;
        }

        if (!isLast)
            return;

        onCompleted(allSucceeded);
        delete this;
    }

    std::function<void(bool)> onCompleted;
    bool failed = false;

    // The buffers still running, and the frame itself until it ends.
    int unfinished = 1;
};
} // namespace

struct Frame::Native
{
    Native(Device& deviceToUse,
           void* drawableHandle,
           void* msaaTextureHandle,
           void* depthTextureHandle)
        : device(&deviceToUse)
    {
        if (drawableHandle != nullptr)
            drawable.reset((__bridge NSObject<CAMetalDrawable>*) drawableHandle);

        init(msaaTextureHandle, depthTextureHandle);
    }

    Native(Device& deviceToUse, const OffscreenTarget& target)
        : device(&deviceToUse)
    {
        if (target.colorTexture != nullptr)
            colorTexture.reset((__bridge NSObject<MTLTexture>*) target.colorTexture);

        if (!target.waitsForCompletion)
            unwaited = new UnwaitedWork {target.onCompleted};

        init(target.msaaTexture, target.depthTexture);
    }

    void init(void* msaaTextureHandle, void* depthTextureHandle)
    {
        if (msaaTextureHandle != nullptr)
            msaaTexture.reset((__bridge NSObject<MTLTexture>*) msaaTextureHandle);

        if (depthTextureHandle != nullptr)
            depthTexture.reset((__bridge NSObject<MTLTexture>*) depthTextureHandle);

        openCommandBuffer();
    }

    void openCommandBuffer()
    {
        if (device == nullptr)
            return;

        if (auto queue = (__bridge id<MTLCommandQueue>) device->nativeQueue())
        {
            commandBuffer.reset((NSObject<MTLCommandBuffer>*) [queue commandBuffer]);
            Detail::reportFailureOf((id<MTLCommandBuffer>) commandBuffer.get());
        }
    }

    void timeRenderPass(MTLRenderPassDescriptor* passDescriptor,
                        std::string_view label) const
    {
        if (device == nullptr)
            return;

        auto& timer = device->frameTimer();
        const auto pass = timer.beginPass(label);

        if (pass < 0)
            return;

        auto samples = (__bridge id<MTLCounterSampleBuffer>) timer.nativeSamples();

        if (samples == nil)
            return;

        PassSamples::attach(passDescriptor, samples, pass);
    }

    // Null when the pass counts nothing.
    OcclusionQueries* countOcclusionInto(MTLRenderPassDescriptor* passDescriptor,
                                         const RenderPassDescriptor& descriptor) const
    {
        auto* queries = Frame::occlusionQueriesFor(descriptor);

        if (queries == nullptr)
            return nullptr;

        passDescriptor.visibilityResultBuffer =
            (__bridge id<MTLBuffer>) queries->nativeResults();
        queries->notePass((__bridge void*) commandBuffer.get());
        return queries;
    }

    void noteCommitted() const
    {
        auto buffer = (id<MTLCommandBuffer>) commandBuffer.get();
        auto& frames = FramesInFlight::of(*device);

        if (unwaited == nullptr)
            frames.noteFrame(device->frameIndex(), buffer);
        else
            frames.noteUnwaitedFrame(device->frameIndex(), buffer);
    }

    id<MTLTexture> storeTexture() const
    {
        if (auto d = drawable.get())
            return ((id<CAMetalDrawable>) d).texture;

        return (id<MTLTexture>) colorTexture.get();
    }

    ObjC::Ptr<NSObject<CAMetalDrawable>> drawable;
    ObjC::Ptr<NSObject<MTLTexture>> colorTexture;
    ObjC::Ptr<NSObject<MTLTexture>> msaaTexture;
    ObjC::Ptr<NSObject<MTLTexture>> depthTexture;
    ObjC::Ptr<NSObject<MTLCommandBuffer>> commandBuffer;
    Device* device = nullptr;

    // Null for a frame that waits or presents. Owns itself; ended by ~Frame.
    UnwaitedWork* unwaited = nullptr;
};

namespace
{
void beginFrameOn(Device& device)
{
    device.beginFrame();
    FramesInFlight::of(device).waitToBegin(device.frameIndex());
}
} // namespace

Frame::Frame(Device& device,
             void* drawable,
             void* msaaTexture,
             void* depthTexture,
             float backingScaleToUse)
    : nesting(device, *this)
    , impl(device, drawable, msaaTexture, depthTexture)
    , scale(backingScaleToUse)
{
    beginFrameOn(device);
}

Frame::Frame(Device& device, const OffscreenTarget& target, float backingScaleToUse)
    : nesting(device, *this)
    , impl(device, target)
    , scale(backingScaleToUse)
{
    beginFrameOn(device);
}

Graphics::Point Frame::nativePixelSize() const
{
    auto target = impl->storeTexture();

    if (target == nil)
        return {};

    return {(float) target.width, (float) target.height};
}

namespace
{
constexpr auto maximumScheduleWait = 100 * NSEC_PER_MSEC;

void presentInTransaction(id<MTLCommandBuffer> buffer, id<CAMetalDrawable> drawable)
{
    auto scheduled = dispatch_semaphore_create(0);

    [buffer addScheduledHandler:^(id<MTLCommandBuffer>) {
      dispatch_semaphore_signal(scheduled);
    }];
    [buffer commit];

    const auto deadline = dispatch_time(DISPATCH_TIME_NOW, maximumScheduleWait);
    dispatch_semaphore_wait(scheduled, deadline);
    dispatch_release(scheduled);

    [drawable present];
}

void presentAsynchronously(id<MTLCommandBuffer> buffer, id<CAMetalDrawable> drawable)
{
    [buffer presentDrawable:drawable];
    [buffer commit];
}
} // namespace

Frame::~Frame()
{
    auto buffer = impl->commandBuffer.get();
    auto target = impl->drawable.get();

    if (buffer == nil)
    {
        if (impl->unwaited != nullptr)
            impl->unwaited->frameEnded(false);

        return;
    }

    if (impl->device != nullptr)
    {
        impl->device->trackSubmittedWork((__bridge void*) buffer);
        impl->noteCommitted();

        impl->device->frameTimer().endFrame((__bridge void*) buffer);
    }

    if (target != nil)
    {
        auto drawable = (id<CAMetalDrawable>) target;

        if (((CAMetalLayer*) drawable.layer).presentsWithTransaction)
            presentInTransaction(buffer, drawable);
        else
            presentAsynchronously(buffer, drawable);
    }
    else if (impl->unwaited != nullptr)
    {
        impl->unwaited->add(buffer);
        [buffer commit];
        impl->unwaited->frameEnded(true);
    }
    else
    {
        [buffer commit];
        [buffer waitUntilCompleted];
    }
}

void Frame::flush()
{
    auto buffer = impl->commandBuffer.get();

    if (buffer == nil)
        return;

    if (impl->device != nullptr)
        impl->device->trackSubmittedWork((__bridge void*) buffer);

    if (impl->unwaited != nullptr)
        impl->unwaited->add(buffer);

    [buffer commit];

    impl->openCommandBuffer();
}

RenderPass Frame::beginNativePass(const RenderPassDescriptor& descriptor)
{
    auto target = impl->storeTexture();
    auto buffer = impl->commandBuffer.get();

    if (target == nil || buffer == nil)
        return RenderPass(nullptr);

    auto passDescriptor = [MTLRenderPassDescriptor renderPassDescriptor];
    auto colorAttachment = passDescriptor.colorAttachments[0];

    if (auto msaa = impl->msaaTexture.get())
    {
        colorAttachment.texture = (id<MTLTexture>) msaa;
        colorAttachment.resolveTexture = target;
        colorAttachment.storeAction = MTLStoreActionMultisampleResolve;
    }
    else
    {
        colorAttachment.texture = target;
        colorAttachment.storeAction = MTLStoreActionStore;
    }

    colorAttachment.loadAction =
        descriptor.clear ? MTLLoadActionClear : MTLLoadActionLoad;

    const auto& color = descriptor.clearColor;
    colorAttachment.clearColor =
        MTLClearColorMake(color.r, color.g, color.b, color.a);

    if (auto depth = impl->depthTexture.get())
        attachDepthStencil(passDescriptor,
                           (id<MTLTexture>) depth,
                           nil,
                           descriptor.clearDepth,
                           descriptor.clearStencil,
                           descriptor.depthAction);

    impl->timeRenderPass(passDescriptor, descriptor.label);
    auto* queries = impl->countOcclusionInto(passDescriptor, descriptor);

    auto encoder = [buffer renderCommandEncoderWithDescriptor:passDescriptor];

    return RenderPass((__bridge void*) encoder,
                      (int) target.width,
                      (int) target.height,
                      queries);
}

RenderPass Frame::beginMultiTargetPass(std::span<const ColorTarget> targets,
                            const RenderPassDescriptor& descriptor)
{
    auto buffer = impl->commandBuffer.get();

    if (buffer == nil || !canRenderInto(targets, descriptor))
        return RenderPass(nullptr);

    auto passDescriptor = [MTLRenderPassDescriptor renderPassDescriptor];

    for (auto index = std::size_t {0}; index < targets.size(); ++index)
        attachColor(passDescriptor.colorAttachments[index], targets[index]);

    const auto& first = *targets[0].texture;
    const auto depthFrom = depthSource(targets, descriptor);
    const auto& depthOwner = *depthFrom.texture;

    if (auto depth = (__bridge id<MTLTexture>) depthOwner.nativeDepthTexture())
        attachDepthStencil(
            passDescriptor,
            depth,
            (__bridge id<MTLTexture>) depthOwner.nativeResolvedDepthTexture(),
            descriptor.clearDepth,
            descriptor.clearStencil,
            descriptor.depthAction,
            depthFrom);

    if (targets[0].layerCount > 1)
        passDescriptor.renderTargetArrayLength = (NSUInteger) targets[0].layerCount;

    impl->timeRenderPass(passDescriptor, descriptor.label);
    auto* queries = impl->countOcclusionInto(passDescriptor, descriptor);

    auto encoder = [buffer renderCommandEncoderWithDescriptor:passDescriptor];

    return RenderPass((__bridge void*) encoder,
                      levelWidth(first, targets[0].level),
                      levelHeight(first, targets[0].level),
                      queries);
}

ComputePass Frame::beginCompute(std::string_view label, DispatchOrder order)
{
    auto buffer = impl->commandBuffer.get();

    if (buffer == nil)
        return ComputePass(nullptr, order);

    auto passDescriptor = [MTLComputePassDescriptor computePassDescriptor];

    if (order == DispatchOrder::Concurrent)
        passDescriptor.dispatchType = MTLDispatchTypeConcurrent;

    if (impl->device != nullptr)
    {
        auto& timer = impl->device->frameTimer();
        const auto pass = timer.beginPass(label);

        if (pass >= 0)
        {
            if (auto samples =
                    (__bridge id<MTLCounterSampleBuffer>) timer.nativeSamples())
                PassSamples::attach(passDescriptor, samples, pass);
        }
    }

    return ComputePass((__bridge void*) [(id<MTLCommandBuffer>) buffer
                           computeCommandEncoderWithDescriptor:passDescriptor],
                       order);
}

TextureFormat Frame::nativeDrawableFormat() const
{
    auto target = impl->storeTexture();

    if (target == nil)
        return TextureFormat::BGRA8Unorm;

    switch (target.pixelFormat)
    {
        case MTLPixelFormatRGBA8Unorm:
            return TextureFormat::RGBA8Unorm;
        case MTLPixelFormatRGBA8Unorm_sRGB:
            return TextureFormat::RGBA8UnormSrgb;
        case MTLPixelFormatBGRA8Unorm_sRGB:
            return TextureFormat::BGRA8UnormSrgb;
        case MTLPixelFormatRGBA16Float:
            return TextureFormat::RGBA16Float;
        default:
            return TextureFormat::BGRA8Unorm;
    }
}

bool Frame::copyNativeDrawable(const Texture& destination)
{
    auto target = impl->storeTexture();
    auto buffer = impl->commandBuffer.get();

    if (target == nil || buffer == nil || !canCopyDrawableInto(destination))
        return false;

    if (target.framebufferOnly)
    {
        LOG("eacp: copyDrawable on a view whose drawable is not readable; see "
            "GPUView::setReadableDrawable");
        return false;
    }

    auto copyTarget = (__bridge id<MTLTexture>) destination.nativeTexture();
    auto blit = [(id<MTLCommandBuffer>) buffer blitCommandEncoder];

    [blit copyFromTexture:target
                 sourceSlice:0
                 sourceLevel:0
                sourceOrigin:MTLOriginMake(0, 0, 0)
                  sourceSize:MTLSizeMake(target.width, target.height, 1)
                   toTexture:copyTarget
            destinationSlice:0
            destinationLevel:0
           destinationOrigin:MTLOriginMake(0, 0, 0)];
    [blit endEncoding];

    return true;
}

bool Frame::isNativeValid() const
{
    return impl->storeTexture() != nil && impl->commandBuffer.get() != nil;
}

void Frame::resumeRecording()
{
}

void* Frame::nativeRecording() const
{
    return (__bridge void*) impl->commandBuffer.get();
}
} // namespace eacp::GPU
