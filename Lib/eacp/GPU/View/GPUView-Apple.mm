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

#include <eacp/Core/ObjC/ObjC.h>
#include <eacp/Graphics/Image/Image.h>
#include <eacp/Graphics/Image/ImageOps.h>
#include <eacp/Graphics/Layers/ImmediateLayerClass.h>
#include <eacp/Graphics/Primitives/GraphicUtils.h>

#include <algorithm>
#include <cmath>

namespace eacp::GPU
{
namespace
{
// Suppresses implicit Core Animation actions so the layer tracks the view's
// size instantly during live resize instead of animating to it (matches the
// Immediate* layer convention in eacp::Graphics).
Class getImmediateMetalLayerClass()
{
    static auto cls = Graphics::makeImmediateLayerClass<CAMetalLayer>(
        "EacpImmediateMetalLayer");
    return cls;
}

// Holds a view's rendering latch for one frame and lets it go however the frame
// ends, so a draw that throws (the Frame still commits and presents as it
// unwinds) leaves the view able to render the next one.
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

// A private render target for an off-screen frame, owned by the caller: a
// new... texture comes back at +1, which the Ptr adopts.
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
        , continuousSwitch([this] { startDisplayLink(); },
                           [this] { stopDisplayLink(); })
    {
        metalLayer = [[getImmediateMetalLayerClass() alloc] init];

        auto metalDevice = (__bridge id<MTLDevice>) Device::shared().nativeDevice();
        metalLayer.get().device = metalDevice;
        metalLayer.get().pixelFormat = MTLPixelFormatBGRA8Unorm;
        metalLayer.get().framebufferOnly = YES;
        metalLayer.get().maximumDrawableCount = framesInFlight;

        // Bounds the wait for a free drawable to one second, so a layer the
        // compositor stopped taking frames from cannot hold the main thread.
        metalLayer.get().allowsNextDrawableTimeout = YES;

        auto base = (__bridge CALayer*) view.getNativeLayer();
        [base addSublayer:metalLayer.get()];
    }

    ~Native()
    {
        stopObservingWindowVisibility();
        [metalLayer.get() removeFromSuperlayer];
    }

    // A CAMetalLayer keeps its drawables until it is destroyed, so the way to
    // give them back is a fresh layer with the same settings in its place.
    void releaseFrameMemory()
    {
        auto* oldLayer = metalLayer.get();
        CAMetalLayer* newLayer = [[getImmediateMetalLayerClass() alloc] init];

        newLayer.device = oldLayer.device;
        newLayer.pixelFormat = oldLayer.pixelFormat;
        newLayer.framebufferOnly = oldLayer.framebufferOnly;
        newLayer.maximumDrawableCount = oldLayer.maximumDrawableCount;
        newLayer.allowsNextDrawableTimeout = oldLayer.allowsNextDrawableTimeout;
        newLayer.opaque = oldLayer.opaque;
        newLayer.frame = oldLayer.frame;
        newLayer.contentsScale = oldLayer.contentsScale;

        [oldLayer.superlayer replaceSublayer:oldLayer with:newLayer];
        metalLayer = newLayer;

        msaaTexture.release();
        depthTexture.release();
    }

    void updateSize()
    {
        auto scale = platformBackingScale(view);

        auto bounds = Graphics::toCGRect(view.getLocalBounds());
        auto pixelWidth = (NSUInteger) (bounds.size.width * scale);
        auto pixelHeight = (NSUInteger) (bounds.size.height * scale);

        metalLayer.get().frame = bounds;
        metalLayer.get().contentsScale = scale;
        metalLayer.get().drawableSize = CGSizeMake(pixelWidth, pixelHeight);

        updateMultisampleTexture(pixelWidth, pixelHeight);
        updateDepthTexture(pixelWidth, pixelHeight);

        // Notify after the layer is consistent at the new scale, so a handler
        // rebuilding pixel-sized resources sees the size it will draw into.
        // Skipped on the first pass: there is no previous scale to differ from,
        // and backingScale() already reports the initial value.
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
        if (sampleCount <= 1 || width == 0 || height == 0)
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
        textureDescriptor.sampleCount = (NSUInteger) sampleCount;
        textureDescriptor.usage = MTLTextureUsageRenderTarget;
        textureDescriptor.storageMode = MTLStorageModePrivate;

        msaaTexture = [metalDevice newTextureWithDescriptor:textureDescriptor];
    }

    // One texture for both planes, in the combined format when the stencil one
    // is wanted - which is how both APIs spell a depth-stencil attachment, and
    // why setStencil implies depth.
    MTLPixelFormat depthAttachmentFormat() const
    {
        return stencilEnabled ? MTLPixelFormatDepth32Float_Stencil8
                              : MTLPixelFormatDepth32Float;
    }

    void updateDepthTexture(NSUInteger width, NSUInteger height)
    {
        if (! depthEnabled || width == 0 || height == 0)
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

        // The depth attachment must match the colour attachment's sample count.
        if (sampleCount > 1)
        {
            textureDescriptor.textureType = MTLTextureType2DMultisample;
            textureDescriptor.sampleCount = (NSUInteger) sampleCount;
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
        displayLink->setMaxFps(maxFps);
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

        lastDrawableWait = 0.0;
        renderingFromDisplayLink = true;
        view.renderNow();
        renderingFromDisplayLink = false;

        skipsNextLinkFrame = drawableQueueNeedsToDrain(time);
    }

    // A tick that had to wait for a drawable found every one of them held:
    // shown, or queued for a refresh to come. Rendering once per refresh never
    // empties that queue again, so every later tick would wait as long on the
    // main thread too, and input with it: about a whole refresh on iOS, and up
    // to two thirds of one on a 120 Hz Mac. Skipping one frame lets the queue
    // drain, which takes one or two skips after the link starts and none after.
    bool drawableQueueNeedsToDrain(Threads::FrameTime time)
    {
        return lastDrawableWait > refreshInterval(time) * 0.5;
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

    // A display-link frame presents asynchronously, so a window the compositor
    // is not scheduling cannot block the main thread on it. Every other frame,
    // and every frame of a live resize, presents inside the CATransaction so
    // new content lands with the layer's new size.
    bool shouldPresentWithTransaction()
    {
        return !renderingFromDisplayLink || platformIsInLiveResize(view);
    }

    GPUView& view;
    int sampleCount = 4;
    int maxFps = 0;

    // The layer's pool of drawables, not a queue of finished frames: three keeps
    // a free buffer ready so nextDrawable never blocks. Lowering it costs
    // latency rather than saving it. See GPUView::setFramesInFlight.
    int framesInFlight = 3;
    bool continuous = false;
    bool transparent = false;
    bool renderingFromDisplayLink = false;
    bool skipsNextLinkFrame = false;

    // How long the last frame waited in nextDrawable, in seconds.
    double lastDrawableWait = 0.0;

    // Set while a frame of this view is open, so one nested in it on the same
    // view is refused rather than taking a second drawable of the layer.
    bool rendering = false;
    bool depthEnabled = false;
    bool stencilEnabled = false;

    // Device pixels per logical point, refreshed by updateSize(). Zero until the
    // first update, which is how the initial scale is told apart from a change.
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

int GPUView::sampleCount() const
{
    return impl->sampleCount;
}

void GPUView::setSampleCount(int count)
{
    impl->sampleCount = count;
}

void GPUView::setDepth(bool enabled)
{
    impl->depthEnabled = enabled;

    // The stencil plane lives in the depth attachment, so turning the
    // attachment off takes the plane with it rather than leaving hasStencil()
    // claiming a buffer that is gone.
    if (! enabled)
        impl->stencilEnabled = false;

    impl->updateSize();
}

bool GPUView::hasDepth() const
{
    return impl->depthEnabled;
}

void GPUView::setStencil(bool enabled)
{
    impl->stencilEnabled = enabled;

    if (enabled)
        impl->depthEnabled = true;

    impl->updateSize();
}

bool GPUView::hasStencil() const
{
    return impl->stencilEnabled;
}

void GPUView::setContinuous(bool continuous)
{
    impl->continuous = continuous;
    impl->setContinuous(continuous);
}

bool GPUView::isContinuous() const
{
    return impl->continuous;
}

void GPUView::setReadableDrawable(bool readable)
{
    impl->metalLayer.get().framebufferOnly = readable ? NO : YES;
}

bool GPUView::hasReadableDrawable() const
{
    return impl->metalLayer.get().framebufferOnly == NO;
}

void GPUView::setMaxFps(int fps)
{
    impl->maxFps = fps;

    if (impl->displayLink != nullptr)
        impl->displayLink->setMaxFps(fps);
}

int GPUView::maxFps() const
{
    return impl->maxFps;
}

void GPUView::setFramesInFlight(int count)
{
    // Metal accepts two or three; one would leave the GPU idle waiting on the
    // display.
    impl->framesInFlight = count < 2 ? 2 : (count > 3 ? 3 : count);
    impl->metalLayer.get().maximumDrawableCount = impl->framesInFlight;
}

int GPUView::framesInFlight() const
{
    return impl->framesInFlight;
}

void GPUView::setTransparent(bool shouldBeTransparent)
{
    impl->transparent = shouldBeTransparent;
    impl->metalLayer.get().opaque = !shouldBeTransparent;
}

bool GPUView::isTransparent() const
{
    return impl->transparent;
}

// Serves both events: the drawable follows the new bounds or the new scale, and
// updateSize() fires onBackingScaleChanged for itself when the scale is what
// moved.
void GPUView::resizeStarted()
{
    impl->updateSize();
    impl->refreshWindowVisibility();
}

void GPUView::resizeFinished()
{
    // Synchronously inside the layout pass, and after the subclass has answered
    // the new size: presentsWithTransaction makes this the frame the compositor
    // shows, so it has to be drawn with the new projection.
    renderNow();
}

void GPUView::visibilityChanged(bool isVisible)
{
    if (!isVisible)
    {
        impl->releaseFrameMemory();
        return;
    }

    impl->updateSize();
    repaint();
}

float GPUView::backingScale() const
{
    if (renderScale > 0.f)
        return renderScale;

    // updateSize() has not run before the view is first laid out, so fall back to
    // asking the platform rather than reporting a nonsense zero.
    if (impl->backingScale > 0.f)
        return impl->backingScale;

    return (float) platformBackingScale(const_cast<GPUView&>(*this));
}

void GPUView::paint(Graphics::Context& context)
{
    // A snapshot captures GPU content via renderNativeContent (off-screen); the
    // live renderNow() here would present an on-screen frame as a side effect.
    if (context.isSnapshot())
        return;

    impl->refreshWindowVisibility();

    // While the display link drives the view, its next tick draws whatever
    // this repaint asked for. Drawing here as well would be a second frame per
    // refresh, presented in a transaction the main thread waits on, and would
    // fill the drawable queue the link's own frames then wait on. A live
    // resize still draws here, so new content lands with the new size.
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
        impl->lastDrawableWait = CACurrentMediaTime() - waitStart;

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
    auto samples = (NSUInteger) impl->sampleCount;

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

        // The resolve/store target is single-sampled; content renders into the
        // MSAA texture and resolves into it, mirroring the on-screen path.
        auto ownedColor = makeTarget(MTLPixelFormatBGRA8Unorm, false);
        auto ownedMultisample = samples > 1
                                    ? makeTarget(MTLPixelFormatBGRA8Unorm, true)
                                    : OwnedTexture {};
        auto ownedDepth = impl->depthEnabled
                              ? makeTarget(impl->depthAttachmentFormat(),
                                           samples > 1)
                              : OwnedTexture {};
        auto colorTexture = (id<MTLTexture>) ownedColor.get();

        {
            auto target = OffscreenTarget {(__bridge void*) colorTexture,
                                           (__bridge void*) ownedMultisample.get(),
                                           (__bridge void*) ownedDepth.get()};
            auto frame = Frame(Device::shared(), target, scale);

            // Rendered as a view of this scale: a snapshot at 1x on a 2x
            // display would otherwise rasterize its masks and glyphs, and
            // place its scissor rects, for pixels twice the size of the ones
            // it is drawn into.
            renderScale = scale;
            render(frame);
            renderScale = 0.f;
        }

        // Copy the private colour texture into a shared buffer so the CPU can
        // read it (robust across unified and discrete GPUs).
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

        // BGRA8 premultiplied (how Core Animation composites the Metal layer) ->
        // straight-alpha RGBA (what Image holds).
        return Graphics::imageFromPremultipliedBgra(
            (const std::uint8_t*) readback.contents,
            (int) pixelWidth,
            (int) pixelHeight,
            rowBytes);
    }
}

bool GPUView::renderNativeContentToTarget(void* nativeTarget, float)
{
    auto pixelBuffer = (CVPixelBufferRef) nativeTarget;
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
    auto samples = (NSUInteger) impl->sampleCount;

    const auto logicalWidth = getLocalBounds().w;
    const auto targetScale =
        logicalWidth > 0.f ? (float) pixelWidth / logicalWidth : backingScale();

    @autoreleasepool
    {
        // The colour target aliases the CVPixelBuffer's IOSurface, so render()
        // writes straight into the buffer the encoder will read -- no read-back.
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
        auto depthTexture = impl->depthEnabled
                              ? makeTarget(impl->depthAttachmentFormat(),
                                           samples > 1)
                              : OwnedTexture {};

        auto target = OffscreenTarget {(__bridge void*) colorTexture.get(),
                                       (__bridge void*) msaaTexture.get(),
                                       (__bridge void*) depthTexture.get()};

        // Measured against the view rather than taken from the caller: the
        // recorder sizes its buffers from a probe and rounds them to even, so
        // the encoder's `scale` is not the one this buffer actually came out at,
        // and it is this one that makes frame.logicalSize() the view's bounds.
        auto frame = Frame(Device::shared(), target, targetScale);
        render(frame);
    }

    return true;
}
} // namespace eacp::GPU
