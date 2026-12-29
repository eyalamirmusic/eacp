#import <CoreVideo/CoreVideo.h>
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

#include "ContinuousRenderSwitch.h"
#include "GPUView.h"
#include "GPUViewBacking-Apple.h"

#include "../Device/Device.h"
#include "../Device/MetalErrors-Apple.h"
#include "../Frame/Frame.h"
#include "../Frame/FramesInFlight-Apple.h"

#include <eacp/Core/ObjC/ObjC.h>
#include <eacp/Graphics/Image/Image.h>
#include <eacp/Graphics/Image/ImageOps.h>
#include <eacp/Graphics/Layers/ImmediateLayerClass.h>

#include <algorithm>
#include <eacp/Graphics/Primitives/GraphicUtils.h>

#include <algorithm>
#include <cmath>

namespace eacp::GPU
{
namespace
{
Class getImmediateMetalLayerClass()
{
    static auto cls = Graphics::makeImmediateLayerClass<CAMetalLayer>(
        "EacpImmediateMetalLayer");
    return cls;
}

struct RenderingLatch
{
    explicit RenderingLatch(bool& latchToUse)
        : latch(latchToUse)
    {
        latch = true;
    }

    ~RenderingLatch() { latch = false; }

    RenderingLatch(const RenderingLatch&) = delete;
    RenderingLatch& operator=(const RenderingLatch&) = delete;

    bool& latch;
};

using OwnedTexture = ObjC::Ptr<NSObject<MTLTexture>>;

// The texture comes back at +1, adopted by the Ptr.
OwnedTexture makeRenderTarget(id<MTLDevice> device,
                              MTLPixelFormat format,
                              NSUInteger width,
                              NSUInteger height,
                              NSUInteger samples)
{
    auto descriptor = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
                                                                         width:width
                                                                        height:height
                                                                     mipmapped:NO];
    descriptor.usage = MTLTextureUsageRenderTarget;
    descriptor.storageMode = MTLStorageModePrivate;

    if (samples > 1)
    {
        descriptor.textureType = MTLTextureType2DMultisample;
        descriptor.sampleCount = samples;
    }

    return OwnedTexture {[device newTextureWithDescriptor:descriptor]};
}
} // namespace

struct GPUView::Native
{
    explicit Native(GPUView& viewToUse)
        : view(viewToUse)
        , settings(viewToUse.settings)
        , continuousSwitch([this] { startDisplayLink(); },
                           [this] { stopDisplayLink(); })
    {
        metalLayer = [[getImmediateMetalLayerClass() alloc] init];

        auto metalDevice = (__bridge id<MTLDevice>) Device::shared().nativeDevice();
        metalLayer.get().device = metalDevice;
        metalLayer.get().pixelFormat = MTLPixelFormatBGRA8Unorm;
        metalLayer.get().framebufferOnly = YES;
        metalLayer.get().maximumDrawableCount = settings.framesInFlight;

        metalLayer.get().allowsNextDrawableTimeout = YES;

        auto base = (__bridge CALayer*) view.getNativeLayer();
        [base addSublayer:metalLayer.get()];
    }

    ~Native()
    {
        stopObservingWindowVisibility();
        [metalLayer.get() removeFromSuperlayer];
    }

    bool renderInto(CVPixelBufferRef pixelBuffer, OffscreenTarget target);

    void updateSize()
    {
        auto displayScale = platformBackingScale(view);
        auto scale = displayScale * settings.renderScale;

        auto bounds = Graphics::toCGRect(view.getLocalBounds());
        auto pixelWidth = (NSUInteger) (bounds.size.width * scale);
        auto pixelHeight = (NSUInteger) (bounds.size.height * scale);

        metalLayer.get().frame = bounds;
        metalLayer.get().contentsScale = displayScale;
        metalLayer.get().drawableSize = CGSizeMake(pixelWidth, pixelHeight);

        updateMultisampleTexture(pixelWidth, pixelHeight);
        updateDepthTexture(pixelWidth, pixelHeight);

        const auto newScale = (float) scale;

        if (backingScale > 0.f && newScale != backingScale)
        {
            backingScale = newScale;
            view.onBackingScaleChanged(newScale);
        }
        else
        {
            backingScale = newScale;
        }
    }

    void updateMultisampleTexture(NSUInteger width, NSUInteger height)
    {
        if (settings.sampleCount <= 1 || width == 0 || height == 0)
        {
            msaaTexture.release();
            return;
        }

        auto metalDevice = (__bridge id<MTLDevice>) Device::shared().nativeDevice();

        auto textureDescriptor = [MTLTextureDescriptor
            texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                         width:width
                                        height:height
                                     mipmapped:NO];
        textureDescriptor.textureType = MTLTextureType2DMultisample;
        textureDescriptor.sampleCount = (NSUInteger) settings.sampleCount;
        textureDescriptor.usage = MTLTextureUsageRenderTarget;
        textureDescriptor.storageMode = MTLStorageModePrivate;

        msaaTexture = [metalDevice newTextureWithDescriptor:textureDescriptor];
    }

    MTLPixelFormat depthAttachmentFormat() const
    {
        return settings.stencil ? MTLPixelFormatDepth32Float_Stencil8
                              : MTLPixelFormatDepth32Float;
    }

    void updateDepthTexture(NSUInteger width, NSUInteger height)
    {
        if (! settings.depth || width == 0 || height == 0)
        {
            depthTexture.release();
            return;
        }

        auto metalDevice = (__bridge id<MTLDevice>) Device::shared().nativeDevice();

        auto textureDescriptor = [MTLTextureDescriptor
            texture2DDescriptorWithPixelFormat:depthAttachmentFormat()
                                         width:width
                                        height:height
                                     mipmapped:NO];

        if (settings.sampleCount > 1)
        {
            textureDescriptor.textureType = MTLTextureType2DMultisample;
            textureDescriptor.sampleCount = (NSUInteger) settings.sampleCount;
        }

        textureDescriptor.usage = MTLTextureUsageRenderTarget;
        textureDescriptor.storageMode = MTLStorageModePrivate;

        depthTexture = [metalDevice newTextureWithDescriptor:textureDescriptor];
    }

    void setContinuous(bool shouldRun)
    {
        if (shouldRun)
        {
            startObservingWindowVisibility();
            refreshWindowVisibility();
        }

        if (!shouldRun)
            stopObservingWindowVisibility();

        continuousSwitch.setRequested(shouldRun);
    }

    void startDisplayLink()
    {
        if (displayLink != nullptr)
            return;

        displayLink = makeOwned<Threads::DisplayLink>(
            [this](Threads::FrameTime time) { displayLinkTicked(time); });
        displayLink->setMaxFps(settings.maxFps);
    }

    void stopDisplayLink() { displayLink = nullptr; }

    void displayLinkTicked(Threads::FrameTime time)
    {
        const auto visibility = platformViewVisibility(view);

        if (visibility == ViewVisibility::WindowNotVisible)
        {
            continuousSwitch.setWindowVisible(false);
            return;
        }

        if (visibility == ViewVisibility::ViewHidden)
            return;

        view.update(time);

        if (skipsNextLinkFrame)
        {
            skipsNextLinkFrame = false;
            return;
        }

        lastDrawableWaitSeconds = 0.0;
        renderingFromDisplayLink = true;
        view.renderNow();
        renderingFromDisplayLink = false;

        skipsNextLinkFrame = drawableQueueNeedsToDrain(time);
    }

    bool drawableQueueNeedsToDrain(Threads::FrameTime time)
    {
        return lastDrawableWaitSeconds > refreshInterval(time) * 0.5;
    }

    double refreshInterval(Threads::FrameTime time)
    {
        if (time.delta > 0.0)
            return time.delta;

        constexpr auto lastResortFramesPerSecond = 60.0;
        const auto screenRate = platformMaximumFramesPerSecond(view);

        return 1.0 / (screenRate > 0.0 ? screenRate : lastResortFramesPerSecond);
    }

    void refreshWindowVisibility()
    {
        const auto visibility = platformViewVisibility(view);
        continuousSwitch.setWindowVisible(visibility
                                          != ViewVisibility::WindowNotVisible);
    }

    void startObservingWindowVisibility()
    {
        if (visibilityObserver != nullptr)
            return;

        visibilityObserver =
            platformObserveWindowVisibility([this] { refreshWindowVisibility(); });
    }

    void stopObservingWindowVisibility()
    {
        if (visibilityObserver == nullptr)
            return;

        platformStopObservingWindowVisibility(visibilityObserver);
        visibilityObserver = nullptr;
    }

    bool shouldPresentWithTransaction()
    {
        return !renderingFromDisplayLink || platformIsInLiveResize(view);
    }

    GPUView& view;
    GPUViewSettings& settings;
    bool renderingFromDisplayLink = false;
    bool skipsNextLinkFrame = false;
    double lastDrawableWaitSeconds = 0.0;
    bool rendering = false;

    // Zero until the first updateSize().
    float backingScale = 0.f;

    ObjC::Ptr<CAMetalLayer> metalLayer;
    ObjC::Ptr<NSObject<MTLTexture>> msaaTexture;
    ObjC::Ptr<NSObject<MTLTexture>> depthTexture;
    OwningPointer<Threads::DisplayLink> displayLink;
    ContinuousRenderSwitch continuousSwitch;
    void* visibilityObserver = nullptr;
};

GPUView::GPUView()
    : impl(*this)
{
}

GPUView::~GPUView() = default;

GPUViewSettings GPUView::defaultSettings()
{
    auto defaults = GPUViewSettings {};
    defaults.framesInFlight = 3;
    return defaults;
}

int GPUView::clampFramesInFlight(int count)
{
    return std::clamp(count, 2, 3);
}

void GPUView::settingChanged(GPUViewSettings::Field field)
{
    using Field = GPUViewSettings::Field;

    switch (field)
    {
        case Field::DepthStencil:
        case Field::RenderScale:
            impl->updateSize();
            break;

        case Field::Continuous:
            impl->setContinuous(settings.continuous);
            break;

        case Field::ReadableDrawable:
            impl->metalLayer.get().framebufferOnly = settings.readableDrawable ? NO : YES;
            break;

        case Field::Transparent:
            impl->metalLayer.get().opaque = !settings.transparent;
            break;

        case Field::MaxFps:
            if (impl->displayLink != nullptr)
                impl->displayLink->setMaxFps(settings.maxFps);
            break;

        case Field::FramesInFlight:
            impl->metalLayer.get().maximumDrawableCount = settings.framesInFlight;
            break;

        case Field::SampleCount:
            break;
    }
}

void GPUView::resizeStarted()
{
    impl->updateSize();
    impl->refreshWindowVisibility();
}

void GPUView::resizeFinished()
{
    renderNow();
}

float GPUView::backingScale() const
{
    if (snapshotScale > 0.f)
        return snapshotScale;

    if (impl->backingScale > 0.f)
        return impl->backingScale;

    return (float) platformBackingScale(const_cast<GPUView&>(*this))
           * settings.renderScale;
}

void GPUView::paint(Graphics::Context& context)
{
    if (context.isSnapshot())
        return;

    impl->refreshWindowVisibility();

    if (impl->displayLink != nullptr && !platformIsInLiveResize(*this))
        return;

    renderNow();
}

void GPUView::renderNow()
{
    renderFrame([this](Frame& frame) { render(frame); });
}

bool GPUView::renderFrame(const std::function<void(Frame&)>& draw)
{
    auto* layer = impl->metalLayer.get();

    if (impl->rendering || layer.drawableSize.width <= 0)
        return false;

    layer.presentsWithTransaction = impl->shouldPresentWithTransaction();

    @autoreleasepool
    {
        const auto waitStart = CACurrentMediaTime();
        id<CAMetalDrawable> drawable = [layer nextDrawable];
        impl->lastDrawableWaitSeconds = CACurrentMediaTime() - waitStart;

        if (drawable == nil)
            return false;

        auto latch = RenderingLatch {impl->rendering};

        auto frame = Frame(Device::shared(),
                           (__bridge void*) drawable,
                           (__bridge void*) impl->msaaTexture.get(),
                           (__bridge void*) impl->depthTexture.get(),
                           backingScale());
        draw(frame);
    }

    return true;
}

Graphics::Image GPUView::renderNativeContent(float scale)
{
    auto bounds = getLocalBounds();
    auto pixelWidth = (NSUInteger) std::lround(bounds.w * scale);
    auto pixelHeight = (NSUInteger) std::lround(bounds.h * scale);

    if (pixelWidth == 0 || pixelHeight == 0)
        return {};

    auto device = (__bridge id<MTLDevice>) Device::shared().nativeDevice();
    auto samples = (NSUInteger) settings.sampleCount;

    @autoreleasepool
    {
        auto makeTarget = [&](MTLPixelFormat format, bool multisample)
        {
            return makeRenderTarget(device,
                                    format,
                                    pixelWidth,
                                    pixelHeight,
                                    multisample ? samples : 1);
        };

        auto ownedColor = makeTarget(MTLPixelFormatBGRA8Unorm, false);
        auto ownedMultisample = samples > 1
                                    ? makeTarget(MTLPixelFormatBGRA8Unorm, true)
                                    : OwnedTexture {};
        auto ownedDepth = settings.depth
                              ? makeTarget(impl->depthAttachmentFormat(),
                                           samples > 1)
                              : OwnedTexture {};
        auto colorTexture = (id<MTLTexture>) ownedColor.get();

        {
            auto target = OffscreenTarget {(__bridge void*) colorTexture,
                                           (__bridge void*) ownedMultisample.get(),
                                           (__bridge void*) ownedDepth.get()};
            auto frame = Frame(Device::shared(), target, scale);

            snapshotScale = scale;
            render(frame);
            snapshotScale = 0.f;
        }

        auto rowBytes = (NSUInteger) pixelWidth * 4;
        auto ownedReadback = ObjC::Ptr<NSObject<MTLBuffer>> {
            [device newBufferWithLength:rowBytes * pixelHeight
                                options:MTLResourceStorageModeShared]};
        auto readback = (id<MTLBuffer>) ownedReadback.get();

        auto queue = (__bridge id<MTLCommandQueue>) Device::shared().nativeQueue();
        auto commandBuffer = [queue commandBuffer];
        Detail::reportFailureOf(commandBuffer);
        auto blit = [commandBuffer blitCommandEncoder];
        [blit copyFromTexture:colorTexture
                     sourceSlice:0
                     sourceLevel:0
                    sourceOrigin:MTLOriginMake(0, 0, 0)
                      sourceSize:MTLSizeMake(pixelWidth, pixelHeight, 1)
                        toBuffer:readback
               destinationOffset:0
          destinationBytesPerRow:rowBytes
        destinationBytesPerImage:rowBytes * pixelHeight];
        [blit endEncoding];
        [commandBuffer commit];
        [commandBuffer waitUntilCompleted];

        // BGRA8 premultiplied to straight-alpha RGBA.
        return Graphics::imageFromPremultipliedBgra(
            (const std::uint8_t*) readback.contents,
            (int) pixelWidth,
            (int) pixelHeight,
            rowBytes);
    }
}

bool GPUView::renderNativeContentToTarget(void* nativeTarget, float)
{
    return impl->renderInto((CVPixelBufferRef) nativeTarget, {});
}

Graphics::NativeRenderResult GPUView::renderNativeContentToTargetAsync(
    void* nativeTarget, float, const std::function<void(bool)>& done)
{
    auto& device = Device::shared();

    if (!FramesInFlight::of(device).canBeginWithoutWaiting(device.frameIndex() + 1))
        return Graphics::NativeRenderResult::Busy;

    auto target = OffscreenTarget {};
    target.waitsForCompletion = false;
    target.onCompleted = done;

    if (!impl->renderInto((CVPixelBufferRef) nativeTarget, std::move(target)))
        return Graphics::NativeRenderResult::Unavailable;

    return Graphics::NativeRenderResult::Submitted;
}

bool GPUView::Native::renderInto(CVPixelBufferRef pixelBuffer, OffscreenTarget target)
{
    if (pixelBuffer == nullptr)
        return false;

    auto surface = CVPixelBufferGetIOSurface(pixelBuffer);
    if (surface == nullptr)
        return false; // not an IOSurface-backed (Metal-compatible) buffer

    auto pixelWidth = CVPixelBufferGetWidth(pixelBuffer);
    auto pixelHeight = CVPixelBufferGetHeight(pixelBuffer);
    if (pixelWidth == 0 || pixelHeight == 0)
        return false;

    auto device = (__bridge id<MTLDevice>) Device::shared().nativeDevice();
    auto samples = (NSUInteger) settings.sampleCount;

    if (device == nil)
        return false;

    const auto logicalWidth = view.getLocalBounds().w;
    const auto targetScale = logicalWidth > 0.f ? (float) pixelWidth / logicalWidth
                                                : view.backingScale();

    @autoreleasepool
    {
        auto colorDescriptor = [MTLTextureDescriptor
            texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                         width:pixelWidth
                                        height:pixelHeight
                                     mipmapped:NO];
        colorDescriptor.usage = MTLTextureUsageRenderTarget;
        colorDescriptor.storageMode = MTLStorageModeShared;

        auto colorTexture = OwnedTexture {[device newTextureWithDescriptor:colorDescriptor
                                                                 iosurface:surface
                                                                     plane:0]};
        if (! colorTexture)
            return false;

        auto makeTarget = [&](MTLPixelFormat format, bool multisample)
        {
            return makeRenderTarget(device,
                                    format,
                                    pixelWidth,
                                    pixelHeight,
                                    multisample ? samples : 1);
        };

        auto msaaTexture = samples > 1 ? makeTarget(MTLPixelFormatBGRA8Unorm, true)
                                       : OwnedTexture {};
        auto depthTexture = settings.depth
                              ? makeTarget(depthAttachmentFormat(), samples > 1)
                              : OwnedTexture {};

        target.colorTexture = (__bridge void*) colorTexture.get();
        target.msaaTexture = (__bridge void*) msaaTexture.get();
        target.depthTexture = (__bridge void*) depthTexture.get();

        auto frame = Frame(Device::shared(), target, targetScale);
        view.render(frame);
    }

    return true;
}
} // namespace eacp::GPU
