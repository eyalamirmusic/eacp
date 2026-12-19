#include "GPUView.h"
#include <eacp/Graphics/DComp-Windows.h>
#include <eacp/Graphics/Window/CompositionHostWindow-Windows.h>

#include "../Device/Device.h"
#include "../Frame/Frame.h"
#include "../Windows/D3D12Types.h"

#include <eacp/Core/Utils/Singleton.h>
#include <eacp/Core/Utils/UniqueHandle-Windows.h>
#include <eacp/Graphics/Image/Image.h>
#include <eacp/Graphics/Image/ImageOps.h>

#include <algorithm>
#include <cmath>
#include <unordered_set>
#include <utility>

// A GPUView lives on the main thread and renders on Device::shared().

namespace eacp::GPU
{
namespace
{
constexpr int maxFramesInFlight = 3;
constexpr UINT bufferCount = maxFramesInFlight;

struct DeviceResourceHolder
{
    virtual ~DeviceResourceHolder() = default;
    virtual void recreateDeviceResources() = 0;
};

// Main thread only.
std::unordered_set<DeviceResourceHolder*>& liveGPUViews()
{
    return Singleton::getImmortal<std::unordered_set<DeviceResourceHolder*>>();
}
} // namespace

// Called by Device::Native after it rebuilds a removed D3D12 device.
void refreshAllGPUViewsForNewDevice()
{
    for (auto* view: liveGPUViews())
        view->recreateDeviceResources();
}

struct GPUView::Native : DeviceResourceHolder
{
    explicit Native(GPUView& viewToUse)
        : view(viewToUse)
    {
        liveGPUViews().insert(this);

        compositionDevice = Graphics::getCompositionDevice();
        device = static_cast<ID3D12Device*>(Device::shared().nativeDevice());

        if (!compositionDevice || device == nullptr)
            return;

        if (FAILED(compositionDevice->CreateVisual(spriteVisual.GetAddressOf())))
        {
            spriteVisual.Reset();
            return;
        }

        if (auto* container =
                static_cast<IDCompositionVisual2*>(view.getNativeLayer()))
            Graphics::insertVisualAtTop(container, spriteVisual.Get());
    }

    ~Native() override
    {
        liveGPUViews().erase(this);
        stopContinuous();

        getD3D12Context(Device::shared()).waitIdle();

        if (spriteVisual)
            if (auto* container =
                    static_cast<IDCompositionVisual2*>(view.getNativeLayer()))
                container->RemoveVisual(spriteVisual.Get());

        Graphics::commitComposition();
    }

    // App-owned resources rebuild through the view's onDeviceRestored hook.
    void recreateDeviceResources() override
    {
        releaseSwapChain();

        msaaTexture = nullptr;
        depthTexture = nullptr;
        rtvHeap = nullptr;
        dsvHeap = nullptr;

        compositionDevice = Graphics::getCompositionDevice();
        spriteVisual.Reset();

        if (compositionDevice
            && SUCCEEDED(
                compositionDevice->CreateVisual(spriteVisual.GetAddressOf())))
        {
            if (auto* container =
                    static_cast<IDCompositionVisual2*>(view.getNativeLayer()))
                Graphics::insertVisualAtTop(container, spriteVisual.Get());
        }

        device = static_cast<ID3D12Device*>(Device::shared().nativeDevice());

        if (device != nullptr)
            updateSize();

        view.deviceRestored();
        view.onDeviceRestored();
        view.repaint();
    }

    void releaseSwapChain()
    {
        for (auto& buffer: backBuffers)
            buffer = nullptr;

        frameLatencyWaitable.reset();
        swapChain = nullptr;
        frameFences.fill(0);

        if (spriteVisual)
            spriteVisual->SetContent(nullptr);
    }

    void rebuildSwapChain()
    {
        if (!swapChain)
            return;

        getD3D12Context(Device::shared()).waitIdle();
        releaseSwapChain();
        createSwapChain();
        view.repaint();
    }

    bool composesAlpha() const
    {
        return transparent
               || Graphics::isHostWindowTransparent(
                   Graphics::findHostHwndForView(&view));
    }

    static float dpiScale() { return static_cast<float>(GetDpiForSystem()) / 96.f; }

    float drawableScale() const { return dpiScale() * renderScale; }

    // Called from inside render(), the resize waits for the frame to end.
    void updateSize()
    {
        if (rendering)
        {
            sizePending = true;
            return;
        }

        if (!compositionDevice || device == nullptr)
            return;

        auto bounds = view.getLocalBounds();
        auto scale = drawableScale();
        width = static_cast<UINT>(bounds.w * scale);
        height = static_cast<UINT>(bounds.h * scale);

        if (width == 0 || height == 0)
            return;

        if (!swapChain)
            createSwapChain();
        else
            resizeSwapChain();

        applyContentScale();

        updateMultisampleTexture();
        updateDepthTexture();

        notifyScaleChange(scale);
    }

    void notifyScaleChange(float newScale)
    {
        const auto changed = backingScale > 0.f && newScale != backingScale;
        backingScale = newScale;

        if (changed)
            view.onBackingScaleChanged(newScale);
    }

    void createSwapChain()
    {
        auto& context = getD3D12Context(Device::shared());

        if (!context.isValid())
            return;

        auto factory = winrt::com_ptr<IDXGIFactory2>();
        if (FAILED(
                CreateDXGIFactory2(0, __uuidof(IDXGIFactory2), factory.put_void())))
            return;

        DXGI_SWAP_CHAIN_DESC1 descriptor = {};
        descriptor.Width = width;
        descriptor.Height = height;
        descriptor.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        descriptor.SampleDesc.Count = 1;
        descriptor.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        descriptor.BufferCount = bufferCount;
        descriptor.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;

        descriptor.AlphaMode =
            composesAlpha() ? DXGI_ALPHA_MODE_PREMULTIPLIED : DXGI_ALPHA_MODE_IGNORE;

        descriptor.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;

        auto chain = winrt::com_ptr<IDXGISwapChain1>();
        if (FAILED(factory->CreateSwapChainForComposition(
                context.getQueue(), &descriptor, nullptr, chain.put())))
            return;

        swapChain = chain.try_as<IDXGISwapChain3>();

        if (!swapChain)
            return;

        applyFrameLatency();
        frameLatencyWaitable.reset(swapChain->GetFrameLatencyWaitableObject());

        attachSwapChainToVisual();
        createDescriptorHeaps();
        createBackBufferViews();
    }

    void attachSwapChainToVisual()
    {
        if (!spriteVisual || !swapChain)
            return;

        spriteVisual->SetContent(swapChain.get());
        applyContentScale();
        Graphics::commitComposition();
    }

    void applyContentScale()
    {
        auto scale = drawableScale();

        if (spriteVisual && scale > 0.f)
            spriteVisual->SetTransform(
                D2D1::Matrix3x2F::Scale(1.f / scale, 1.f / scale));
    }

    void createDescriptorHeaps()
    {
        if (rtvHeap)
            return;

        D3D12_DESCRIPTOR_HEAP_DESC rtvDesc = {};
        rtvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        constexpr auto msaaTargetViewCount = UINT {1};
        rtvDesc.NumDescriptors = bufferCount + msaaTargetViewCount;

        if (FAILED(device->CreateDescriptorHeap(
                &rtvDesc, __uuidof(ID3D12DescriptorHeap), rtvHeap.put_void())))
            return;

        auto increment =
            device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        auto start = rtvHeap->GetCPUDescriptorHandleForHeapStart();

        for (auto i = UINT {0}; i < bufferCount; ++i)
        {
            rtvHandles[i] = start;
            rtvHandles[i].ptr += static_cast<SIZE_T>(i) * increment;
        }

        msaaViewHandle = start;
        msaaViewHandle.ptr += static_cast<SIZE_T>(bufferCount) * increment;

        D3D12_DESCRIPTOR_HEAP_DESC dsvDesc = {};
        dsvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        dsvDesc.NumDescriptors = 1;

        if (SUCCEEDED(device->CreateDescriptorHeap(
                &dsvDesc, __uuidof(ID3D12DescriptorHeap), dsvHeap.put_void())))
            depthViewHandle = dsvHeap->GetCPUDescriptorHandleForHeapStart();
    }

    void createBackBufferViews()
    {
        if (!swapChain || !rtvHeap)
            return;

        for (auto i = UINT {0}; i < bufferCount; ++i)
        {
            backBuffers[i] = nullptr;

            if (FAILED(swapChain->GetBuffer(
                    i, __uuidof(ID3D12Resource), backBuffers[i].put_void())))
                return;

            device->CreateRenderTargetView(
                backBuffers[i].get(), nullptr, rtvHandles[i]);
        }
    }

    void resizeSwapChain()
    {
        getD3D12Context(Device::shared()).waitIdle();

        for (auto& buffer: backBuffers)
            buffer = nullptr;

        frameFences.fill(0);

        if (FAILED(swapChain->ResizeBuffers(
                bufferCount,
                width,
                height,
                DXGI_FORMAT_UNKNOWN,
                DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT)))
            return;

        createBackBufferViews();
    }

    void updateMultisampleTexture()
    {
        getD3D12Context(Device::shared()).deferRelease(std::move(msaaTexture));

        if (sampleCount <= 1 || width == 0 || height == 0 || device == nullptr
            || !rtvHeap)
            return;

        D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS levels = {};
        levels.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        levels.SampleCount = static_cast<UINT>(sampleCount);

        if (FAILED(device->CheckFeatureSupport(
                D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &levels, sizeof(levels)))
            || levels.NumQualityLevels == 0)
            return;

        D3D12_HEAP_PROPERTIES heap = {};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;

        D3D12_RESOURCE_DESC descriptor = {};
        descriptor.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        descriptor.Width = width;
        descriptor.Height = height;
        descriptor.DepthOrArraySize = 1;
        descriptor.MipLevels = 1;
        descriptor.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        descriptor.SampleDesc.Count = static_cast<UINT>(sampleCount);
        descriptor.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

        if (FAILED(
                device->CreateCommittedResource(&heap,
                                                D3D12_HEAP_FLAG_NONE,
                                                &descriptor,
                                                D3D12_RESOURCE_STATE_RENDER_TARGET,
                                                nullptr,
                                                __uuidof(ID3D12Resource),
                                                msaaTexture.put_void())))
            return;

        device->CreateRenderTargetView(msaaTexture.get(), nullptr, msaaViewHandle);
    }

    void updateDepthTexture()
    {
        getD3D12Context(Device::shared()).deferRelease(std::move(depthTexture));

        if (!depthEnabled || width == 0 || height == 0 || device == nullptr
            || !dsvHeap)
            return;

        auto useMsaa = sampleCount > 1 && msaaTexture != nullptr;

        D3D12_HEAP_PROPERTIES heap = {};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;

        D3D12_RESOURCE_DESC descriptor = {};
        descriptor.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        descriptor.Width = width;
        descriptor.Height = height;
        descriptor.DepthOrArraySize = 1;
        descriptor.MipLevels = 1;
        descriptor.Format = depthAttachmentFormat(stencilEnabled);
        descriptor.SampleDesc.Count = useMsaa ? static_cast<UINT>(sampleCount) : 1;
        descriptor.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

        D3D12_CLEAR_VALUE clearValue = {};
        clearValue.Format = depthAttachmentFormat(stencilEnabled);
        clearValue.DepthStencil.Depth = 1.0f;

        if (FAILED(device->CreateCommittedResource(&heap,
                                                   D3D12_HEAP_FLAG_NONE,
                                                   &descriptor,
                                                   D3D12_RESOURCE_STATE_DEPTH_WRITE,
                                                   &clearValue,
                                                   __uuidof(ID3D12Resource),
                                                   depthTexture.put_void())))
            return;

        device->CreateDepthStencilView(depthTexture.get(), nullptr, depthViewHandle);
    }

    void applyFrameLatency()
    {
        if (swapChain)
            swapChain->SetMaximumFrameLatency(static_cast<UINT>(framesInFlight));
    }

    void render()
    {
        render([this](Frame& frame) { view.render(frame); });
    }

    struct FrameInFlight
    {
        FrameInFlight(Native& nativeToUse, D3D12Context& contextToUse, UINT index)
            : native(nativeToUse)
            , context(contextToUse)
            , bufferIndex(index)
        {
            native.rendering = true;
        }

        ~FrameInFlight()
        {
            native.frameFences[bufferIndex] = context.lastSubmitted();
            native.rendering = false;
        }

        FrameInFlight(const FrameInFlight&) = delete;
        FrameInFlight& operator=(const FrameInFlight&) = delete;

        Native& native;
        D3D12Context& context;
        UINT bufferIndex;
    };

    // Not re-entrant: a call from inside a frame of this view returns false.
    bool render(const std::function<void(Frame&)>& draw)
    {
        auto& context = getD3D12Context(Device::shared());

        if (rendering || !swapChain || !context.isValid() || width == 0
            || height == 0)
            return false;

        if (frameLatencyWaitable)
            WaitForSingleObjectEx(frameLatencyWaitable.get(), 1000, TRUE);

        auto index = swapChain->GetCurrentBackBufferIndex();

        if (index >= bufferCount || backBuffers[index] == nullptr)
            return false;

        context.waitFor(frameFences[index]);

        D3D12Drawable drawable = {};
        drawable.swapChain = swapChain.get();
        drawable.backBuffer = backBuffers[index].get();
        drawable.backBufferView = rtvHandles[index];
        drawable.width = width;
        drawable.height = height;

        auto useMsaa = sampleCount > 1 && msaaTexture != nullptr;

        D3D12MsaaTarget msaa = {};
        if (useMsaa)
        {
            msaa.texture = msaaTexture.get();
            msaa.view = msaaViewHandle;
        }

        auto useDepth = depthEnabled && depthTexture != nullptr;

        D3D12DepthTarget depth = {};
        if (useDepth)
        {
            depth.view = depthViewHandle;
            depth.stencil = stencilEnabled;
        }

        {
            auto inFlight = FrameInFlight {*this, context, index};

            auto frame = Frame(Device::shared(),
                               &drawable,
                               useMsaa ? &msaa : nullptr,
                               useDepth ? &depth : nullptr,
                               drawableScale());
            draw(frame);
        }

        if (std::exchange(sizePending, false))
        {
            updateSize();
            view.repaint();
        }

        checkDeviceRemoved();
        return true;
    }

    void checkDeviceRemoved()
    {
        if (device == nullptr)
            return;

        const auto reason = device->GetDeviceRemovedReason();

        if (SUCCEEDED(reason))
            return;

        LOGF_ONCE("GPUView: the D3D12 device was removed, reason 0x{:08X}",
                  static_cast<unsigned long>(reason));

        Threads::callAsync(
            [] { Graphics::handleDeviceLossIfNeeded(DXGI_ERROR_DEVICE_REMOVED); });
    }

    // Each tick runs update(); the frame itself renders from the next WM_PAINT.
    void startContinuous()
    {
        if (displayLink == nullptr)
        {
            auto func = [this](Threads::FrameTime time)
            {
                view.update(time);
                view.repaint();
            };

            displayLink.create(func);
            displayLink->setMaxFps(maxFps);
        }
    }

    void stopContinuous() { displayLink = nullptr; }

    GPUView& view;
    int sampleCount = 4;
    int maxFps = 0;

    int framesInFlight = 2;
    Windows::UniqueHandle frameLatencyWaitable;

    bool continuous = false;

    bool readableDrawable = false;
    bool rendering = false;
    bool sizePending = false;
    bool transparent = false;
    bool depthEnabled = false;
    bool stencilEnabled = false;
    UINT width = 0;
    UINT height = 0;

    // Device pixels per logical point; zero until the first updateSize().
    float backingScale = 0.f;
    float renderScale = 1.f;

    IDCompositionDesktopDevice* compositionDevice = nullptr;
    Microsoft::WRL::ComPtr<IDCompositionVisual2> spriteVisual;
    ID3D12Device* device = nullptr;

    winrt::com_ptr<IDXGISwapChain3> swapChain;
    Array<winrt::com_ptr<ID3D12Resource>, bufferCount> backBuffers;
    Array<D3D12_CPU_DESCRIPTOR_HANDLE, bufferCount> rtvHandles = {};
    Array<std::uint64_t, bufferCount> frameFences = {};

    winrt::com_ptr<ID3D12DescriptorHeap> rtvHeap;
    winrt::com_ptr<ID3D12DescriptorHeap> dsvHeap;
    D3D12_CPU_DESCRIPTOR_HANDLE msaaViewHandle = {};
    D3D12_CPU_DESCRIPTOR_HANDLE depthViewHandle = {};

    winrt::com_ptr<ID3D12Resource> msaaTexture;
    winrt::com_ptr<ID3D12Resource> depthTexture;

    OwningPointer<Threads::DisplayLink> displayLink;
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
    impl->updateMultisampleTexture();
    impl->updateDepthTexture();
}

void GPUView::setDepth(bool enabled)
{
    impl->depthEnabled = enabled;

    if (!enabled)
        impl->stencilEnabled = false;

    impl->updateDepthTexture();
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

    impl->updateDepthTexture();
}

bool GPUView::hasStencil() const
{
    return impl->stencilEnabled;
}

void GPUView::setContinuous(bool continuous)
{
    impl->continuous = continuous;

    if (continuous)
        impl->startContinuous();
    else
        impl->stopContinuous();
}

bool GPUView::isContinuous() const
{
    return impl->continuous;
}

void GPUView::setReadableDrawable(bool readable)
{
    impl->readableDrawable = readable;
}

bool GPUView::hasReadableDrawable() const
{
    return impl->readableDrawable;
}

void GPUView::setTransparent(bool shouldBeTransparent)
{
    if (impl->transparent == shouldBeTransparent)
        return;

    impl->transparent = shouldBeTransparent;
    impl->rebuildSwapChain();
}

bool GPUView::isTransparent() const
{
    return impl->transparent;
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
    impl->framesInFlight =
        count < 1 ? 1 : (count > maxFramesInFlight ? maxFramesInFlight : count);
    impl->applyFrameLatency();
}

int GPUView::framesInFlight() const
{
    return impl->framesInFlight;
}

void GPUView::resizeStarted()
{
    impl->updateSize();
    repaint();
}

void GPUView::resizeFinished() {}

float GPUView::backingScale() const
{
    if (snapshotScale > 0.f)
        return snapshotScale;

    return impl->drawableScale();
}

void GPUView::setRenderScale(float scale)
{
    const auto clamped = clampRenderScale(scale);

    if (clamped == impl->renderScale)
        return;

    impl->renderScale = clamped;
    impl->updateSize();

    Graphics::commitComposition();
    repaint();
}

float GPUView::renderScale() const
{
    return impl->renderScale;
}

void GPUView::paint(Graphics::Context& context)
{
    if (context.isSnapshot())
        return;

    renderNow();
}

void GPUView::renderNow()
{
    impl->render();
}

bool GPUView::renderFrame(const std::function<void(Frame&)>& draw)
{
    return impl->render(draw);
}

namespace
{
winrt::com_ptr<ID3D12Resource>
    makeSnapshotTexture(ID3D12Device* device,
                        UINT width,
                        UINT height,
                        DXGI_FORMAT format,
                        UINT sampleCount,
                        D3D12_RESOURCE_FLAGS flags,
                        D3D12_RESOURCE_STATES initialState,
                        const D3D12_CLEAR_VALUE* clearValue)
{
    D3D12_HEAP_PROPERTIES heap = {};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;

    D3D12_RESOURCE_DESC descriptor = {};
    descriptor.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    descriptor.Width = width;
    descriptor.Height = height;
    descriptor.DepthOrArraySize = 1;
    descriptor.MipLevels = 1;
    descriptor.Format = format;
    descriptor.SampleDesc.Count = sampleCount;
    descriptor.Flags = flags;

    winrt::com_ptr<ID3D12Resource> resource;
    if (FAILED(device->CreateCommittedResource(&heap,
                                               D3D12_HEAP_FLAG_NONE,
                                               &descriptor,
                                               initialState,
                                               clearValue,
                                               __uuidof(ID3D12Resource),
                                               resource.put_void())))
        return {};

    return resource;
}
} // namespace

Graphics::Image GPUView::renderNativeContent(float scale)
{
    auto bounds = getLocalBounds();
    auto pixelWidth = static_cast<UINT>(std::lround(bounds.w * scale));
    auto pixelHeight = static_cast<UINT>(std::lround(bounds.h * scale));

    if (pixelWidth == 0 || pixelHeight == 0)
        return {};

    auto& context = getD3D12Context(Device::shared());
    if (!context.isValid())
        return {};

    auto* device = context.getDevice();
    auto samples = static_cast<UINT>(impl->sampleCount);
    auto useMsaa = samples > 1;
    auto useDepth = impl->depthEnabled;

    constexpr auto colorFormat = DXGI_FORMAT_B8G8R8A8_UNORM;

    winrt::com_ptr<ID3D12DescriptorHeap> rtvHeap;
    D3D12_DESCRIPTOR_HEAP_DESC rtvHeapDesc = {};
    rtvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvHeapDesc.NumDescriptors = 2;
    if (FAILED(device->CreateDescriptorHeap(
            &rtvHeapDesc, __uuidof(ID3D12DescriptorHeap), rtvHeap.put_void())))
        return {};

    auto rtvSize =
        device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    auto colorRtv = rtvHeap->GetCPUDescriptorHandleForHeapStart();
    auto msaaRtv = colorRtv;
    msaaRtv.ptr += rtvSize;

    auto colorInitial = useMsaa ? D3D12_RESOURCE_STATE_RESOLVE_DEST
                                : D3D12_RESOURCE_STATE_RENDER_TARGET;
    auto colorTexture = makeSnapshotTexture(device,
                                            pixelWidth,
                                            pixelHeight,
                                            colorFormat,
                                            1,
                                            D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                                            colorInitial,
                                            nullptr);
    if (!colorTexture)
        return {};

    device->CreateRenderTargetView(colorTexture.get(), nullptr, colorRtv);

    winrt::com_ptr<ID3D12Resource> msaaTexture;
    if (useMsaa)
    {
        msaaTexture = makeSnapshotTexture(device,
                                          pixelWidth,
                                          pixelHeight,
                                          colorFormat,
                                          samples,
                                          D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                                          D3D12_RESOURCE_STATE_RENDER_TARGET,
                                          nullptr);
        if (!msaaTexture)
            return {};

        device->CreateRenderTargetView(msaaTexture.get(), nullptr, msaaRtv);
    }

    winrt::com_ptr<ID3D12DescriptorHeap> dsvHeap;
    winrt::com_ptr<ID3D12Resource> depthTexture;
    D3D12_CPU_DESCRIPTOR_HANDLE depthDsv = {};

    if (useDepth)
    {
        D3D12_DESCRIPTOR_HEAP_DESC dsvHeapDesc = {};
        dsvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        dsvHeapDesc.NumDescriptors = 1;

        if (SUCCEEDED(device->CreateDescriptorHeap(
                &dsvHeapDesc, __uuidof(ID3D12DescriptorHeap), dsvHeap.put_void())))
        {
            D3D12_CLEAR_VALUE clearValue = {};
            clearValue.Format = depthAttachmentFormat(impl->stencilEnabled);
            clearValue.DepthStencil.Depth = 1.0f;

            depthTexture =
                makeSnapshotTexture(device,
                                    pixelWidth,
                                    pixelHeight,
                                    depthAttachmentFormat(impl->stencilEnabled),
                                    useMsaa ? samples : 1,
                                    D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL,
                                    D3D12_RESOURCE_STATE_DEPTH_WRITE,
                                    &clearValue);

            if (depthTexture)
            {
                depthDsv = dsvHeap->GetCPUDescriptorHandleForHeapStart();
                device->CreateDepthStencilView(
                    depthTexture.get(), nullptr, depthDsv);
            }
        }
    }

    D3D12Drawable colorTarget = {};
    colorTarget.backBuffer = colorTexture.get();
    colorTarget.backBufferView = colorRtv;
    colorTarget.width = pixelWidth;
    colorTarget.height = pixelHeight;

    D3D12MsaaTarget msaaTarget = {};
    if (useMsaa)
    {
        msaaTarget.texture = msaaTexture.get();
        msaaTarget.view = msaaRtv;
        msaaTarget.format = colorFormat;
    }

    D3D12DepthTarget depthTarget = {};
    if (depthTexture)
    {
        depthTarget.view = depthDsv;
        depthTarget.stencil = impl->stencilEnabled;
    }

    {
        OffscreenTarget target = {};
        target.colorTexture = &colorTarget;
        target.msaaTexture = useMsaa ? &msaaTarget : nullptr;
        target.depthTexture = depthTexture ? &depthTarget : nullptr;

        auto frame = Frame(Device::shared(), target, scale);

        snapshotScale = scale;
        render(frame);
        snapshotScale = 0.f;
    }

    auto colorDesc = colorTexture->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint = {};
    UINT64 totalBytes = 0;
    device->GetCopyableFootprints(
        &colorDesc, 0, 1, 0, &footprint, nullptr, nullptr, &totalBytes);

    D3D12_HEAP_PROPERTIES readbackHeap = {};
    readbackHeap.Type = D3D12_HEAP_TYPE_READBACK;

    D3D12_RESOURCE_DESC bufferDesc = {};
    bufferDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    bufferDesc.Width = totalBytes;
    bufferDesc.Height = 1;
    bufferDesc.DepthOrArraySize = 1;
    bufferDesc.MipLevels = 1;
    bufferDesc.Format = DXGI_FORMAT_UNKNOWN;
    bufferDesc.SampleDesc.Count = 1;
    bufferDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    winrt::com_ptr<ID3D12Resource> readback;
    if (FAILED(device->CreateCommittedResource(&readbackHeap,
                                               D3D12_HEAP_FLAG_NONE,
                                               &bufferDesc,
                                               D3D12_RESOURCE_STATE_COPY_DEST,
                                               nullptr,
                                               __uuidof(ID3D12Resource),
                                               readback.put_void())))
        return {};

    auto* commands = context.acquire();

    D3D12_TEXTURE_COPY_LOCATION dstLocation = {};
    dstLocation.pResource = readback.get();
    dstLocation.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dstLocation.PlacedFootprint = footprint;

    D3D12_TEXTURE_COPY_LOCATION srcLocation = {};
    srcLocation.pResource = colorTexture.get();
    srcLocation.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    srcLocation.SubresourceIndex = 0;

    commands->list->CopyTextureRegion(&dstLocation, 0, 0, 0, &srcLocation, nullptr);
    context.submit(commands);
    context.waitIdle();

    void* mappedPtr = nullptr;
    D3D12_RANGE readRange = {0, static_cast<SIZE_T>(totalBytes)};
    if (FAILED(readback->Map(0, &readRange, &mappedPtr)) || mappedPtr == nullptr)
        return {};

    auto image = Graphics::imageFromPremultipliedBgra(
        static_cast<const std::uint8_t*>(mappedPtr),
        static_cast<int>(pixelWidth),
        static_cast<int>(pixelHeight),
        footprint.Footprint.RowPitch);

    readback->Unmap(0, nullptr);
    return image;
}

bool GPUView::renderNativeContentToTarget(void*, float)
{
    // Unsupported on D3D12: callers fall back to renderNativeContent.
    return false;
}
} // namespace eacp::GPU
