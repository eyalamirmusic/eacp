#include <eacp/Core/Utils/WinInclude.h>

#include "Frame.h"

#include "../CommandBuffer/CopyPlan.h"
#include "../Device/Device.h"
#include "../Timing/TimestampQueries.h"
#include "../Windows/D3D12Types.h"

namespace eacp::GPU
{
struct Frame::Native
{
    Native(Device& deviceToUse,
           void* drawableHandle,
           void* msaaTextureHandle,
           void* depthTextureHandle)
        : device(&deviceToUse)
        , drawable(static_cast<D3D12Drawable*>(drawableHandle))
        , msaa(static_cast<D3D12MsaaTarget*>(msaaTextureHandle))
        , depth(static_cast<D3D12DepthTarget*>(depthTextureHandle))
    {
        if (deviceToUse.isValid() && drawable != nullptr)
            open(context().acquire());
    }

    Native(Device& deviceToUse, const OffscreenTarget& target)
        : device(&deviceToUse)
        , drawable(static_cast<D3D12Drawable*>(target.colorTexture))
        , msaa(static_cast<D3D12MsaaTarget*>(target.msaaTexture))
        , depth(static_cast<D3D12DepthTarget*>(target.depthTexture))
        , offscreen(true)
    {
        if (deviceToUse.isValid() && drawable != nullptr
            && drawable->backBuffer != nullptr)
            open(context().acquire());
    }

    void open(CommandContext* commandsToUse)
    {
        commands = commandsToUse;
        context().setOpenRecording(commands);
    }

    D3D12Context& context() const { return getD3D12Context(*device); }

    // Call after Device::beginFrame(), before anything else is recorded.
    void beginTiming()
    {
        if (commands != nullptr)
            device->frameTimer().beginRecording(commands->list.get());
    }

    void timePass(D3D12Encoder& encoder, std::string_view label)
    {
        auto& timer = device->frameTimer();
        const auto pass = timer.beginPass(label);

        if (pass < 0 || commands == nullptr)
            return;

        auto* heap = static_cast<ID3D12QueryHeap*>(timer.nativeSamples());

        if (heap == nullptr)
            return;

        commands->list->EndQuery(
            heap,
            D3D12_QUERY_TYPE_TIMESTAMP,
            static_cast<UINT>(TimestampQueries::passStart(pass)));

        encoder.queryHeap = heap;
        encoder.endQuery = TimestampQueries::passEnd(pass);
    }

    OcclusionQueries*
        countOcclusionInto(const RenderPassDescriptor& descriptor) const
    {
        auto* queries = Frame::occlusionQueriesFor(descriptor);

        if (queries != nullptr)
            queries->notePass(commands);

        return queries;
    }

    bool useMsaa() const { return msaa != nullptr && msaa->texture != nullptr; }

    void bindRootState(D3D12Context& context, ID3D12GraphicsCommandList* list)
    {
        ID3D12DescriptorHeap* heaps[] = {context.getTextureHeap(),
                                         context.getSamplerHeap()};
        list->SetDescriptorHeaps(2, heaps);
        list->SetGraphicsRootSignature(context.getRenderRootSignature());

        if (const auto unbound = context.getUnboundReadBufferAddress(); unbound != 0)
        {
            for (auto slot = 0; slot < maxUniformSlots; ++slot)
            {
                list->SetGraphicsRootConstantBufferView(renderVertexCBVParam(slot),
                                                        unbound);
                list->SetGraphicsRootConstantBufferView(renderPixelCBVParam(slot),
                                                        unbound);
            }

            for (auto slot = 0; slot < maxBufferSlots; ++slot)
            {
                list->SetGraphicsRootShaderResourceView(renderVertexSRVParam(slot),
                                                        unbound);
                list->SetGraphicsRootShaderResourceView(renderPixelSRVParam(slot),
                                                        unbound);
            }
        }

        const auto nullTexture = context.getNullTextureDescriptor();

        if (nullTexture.ptr == 0)
            return;

        for (auto slot = 0; slot < maxTextureSlots; ++slot)
            list->SetGraphicsRootDescriptorTable(renderTextureParam(slot),
                                                 nullTexture);

        const auto nullSampler = context.getNullSamplerDescriptor();

        if (!hasSamplerTables() || nullSampler.ptr == 0)
            return;

        for (auto slot = 0; slot < samplerTableSlots; ++slot)
            list->SetGraphicsRootDescriptorTable(renderSamplerParam(slot),
                                                 nullSampler);
    }

    Device* device = nullptr;
    CommandContext* commands = nullptr;
    D3D12Drawable* drawable = nullptr;
    D3D12MsaaTarget* msaa = nullptr;
    D3D12DepthTarget* depth = nullptr;
    bool passBegun = false;
    bool offscreen = false;
};

Frame::Frame(Device& device,
             void* drawable,
             void* msaaTexture,
             void* depthTexture,
             float backingScaleToUse)
    : nesting(device, *this)
    , impl(device, drawable, msaaTexture, depthTexture)
    , scale(backingScaleToUse)
{
    device.beginFrame();
    impl->beginTiming();
}

Frame::Frame(Device& device, const OffscreenTarget& target, float backingScaleToUse)
    : nesting(device, *this)
    , impl(device, target)
    , scale(backingScaleToUse)
{
    device.beginFrame();
    impl->beginTiming();
}

Graphics::Point Frame::nativePixelSize() const
{
    if (impl->drawable == nullptr)
        return {};

    return {static_cast<float>(impl->drawable->width),
            static_cast<float>(impl->drawable->height)};
}

Frame::~Frame()
{
    if (impl->commands != nullptr)
        impl->context().setOpenRecording(nullptr);

    if (impl->commands == nullptr || impl->drawable == nullptr)
        return;

    auto* list = impl->commands->list.get();
    auto* backBuffer = impl->drawable->backBuffer;

    if (impl->offscreen)
    {
        if (impl->useMsaa() && backBuffer != nullptr)
        {
            transition(list,
                       impl->msaa->texture,
                       D3D12_RESOURCE_STATE_RENDER_TARGET,
                       D3D12_RESOURCE_STATE_RESOLVE_SOURCE);

            list->ResolveSubresource(
                backBuffer, 0, impl->msaa->texture, 0, impl->msaa->format);

            transition(list,
                       backBuffer,
                       D3D12_RESOURCE_STATE_RESOLVE_DEST,
                       D3D12_RESOURCE_STATE_COPY_SOURCE);
        }
        else if (backBuffer != nullptr)
        {
            transition(list,
                       backBuffer,
                       D3D12_RESOURCE_STATE_RENDER_TARGET,
                       D3D12_RESOURCE_STATE_COPY_SOURCE);
        }

        auto& context = impl->context();

        impl->device->frameTimer().endFrame(list);
        impl->device->frameTimer().noteSubmitted(context.submit(impl->commands));

        context.waitIdle();
        return;
    }

    if (impl->useMsaa() && backBuffer != nullptr)
    {
        transition(list,
                   impl->msaa->texture,
                   D3D12_RESOURCE_STATE_RENDER_TARGET,
                   D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
        transition(list,
                   backBuffer,
                   D3D12_RESOURCE_STATE_PRESENT,
                   D3D12_RESOURCE_STATE_RESOLVE_DEST);

        list->ResolveSubresource(
            backBuffer, 0, impl->msaa->texture, 0, impl->msaa->format);

        transition(list,
                   impl->msaa->texture,
                   D3D12_RESOURCE_STATE_RESOLVE_SOURCE,
                   D3D12_RESOURCE_STATE_RENDER_TARGET);
        transition(list,
                   backBuffer,
                   D3D12_RESOURCE_STATE_RESOLVE_DEST,
                   D3D12_RESOURCE_STATE_PRESENT);
    }
    else if (impl->passBegun && backBuffer != nullptr)
    {
        transition(list,
                   backBuffer,
                   D3D12_RESOURCE_STATE_RENDER_TARGET,
                   D3D12_RESOURCE_STATE_PRESENT);
    }

    impl->device->frameTimer().endFrame(list);
    impl->device->frameTimer().noteSubmitted(impl->context().submit(impl->commands));

    if (impl->drawable->swapChain != nullptr)
        impl->drawable->swapChain->Present(1, 0);
}

void Frame::flush()
{
    if (impl->commands == nullptr)
        return;

    auto& context = impl->context();

    context.setOpenRecording(nullptr);
    context.submit(impl->commands);

    impl->open(context.acquire());
}

TextureFormat Frame::nativeDrawableFormat() const
{
    return TextureFormat::BGRA8Unorm;
}

bool Frame::copyNativeDrawable(const Texture& destination)
{
    if (impl->commands == nullptr || impl->drawable == nullptr
        || impl->drawable->backBuffer == nullptr
        || !canCopyDrawableInto(destination))
        return false;

    auto* data = static_cast<D3D12TextureData*>(destination.nativeTexture());

    if (data == nullptr || data->resource == nullptr)
        return false;

    auto* list = impl->commands->list.get();
    auto* backBuffer = impl->drawable->backBuffer;

    if (impl->useMsaa())
    {
        transition(list,
                   impl->msaa->texture,
                   D3D12_RESOURCE_STATE_RENDER_TARGET,
                   D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
        transitionTextureForUse(
            *impl->commands, *data, D3D12_RESOURCE_STATE_RESOLVE_DEST);

        list->ResolveSubresource(
            data->resource.get(), 0, impl->msaa->texture, 0, impl->msaa->format);

        transition(list,
                   impl->msaa->texture,
                   D3D12_RESOURCE_STATE_RESOLVE_SOURCE,
                   D3D12_RESOURCE_STATE_RENDER_TARGET);
    }
    else
    {
        const auto resting = impl->offscreen || impl->passBegun
                                 ? D3D12_RESOURCE_STATE_RENDER_TARGET
                                 : D3D12_RESOURCE_STATE_PRESENT;

        transition(list, backBuffer, resting, D3D12_RESOURCE_STATE_COPY_SOURCE);
        transitionTextureForUse(
            *impl->commands, *data, D3D12_RESOURCE_STATE_COPY_DEST);

        D3D12_TEXTURE_COPY_LOCATION source = {};
        source.pResource = backBuffer;
        source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;

        D3D12_TEXTURE_COPY_LOCATION target = {};
        target.pResource = data->resource.get();
        target.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;

        list->CopyTextureRegion(&target, 0, 0, 0, &source, nullptr);

        transition(list, backBuffer, D3D12_RESOURCE_STATE_COPY_SOURCE, resting);
    }

    transitionTextureForUse(
        *impl->commands, *data, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    return true;
}

RenderPass Frame::beginNativePass(const RenderPassDescriptor& descriptor)
{
    if (impl->commands == nullptr || impl->drawable == nullptr
        || impl->drawable->backBuffer == nullptr)
        return RenderPass(nullptr);

    auto& context = impl->context();
    auto* list = impl->commands->list.get();

    impl->bindRootState(context, list);

    if (!impl->useMsaa() && !impl->passBegun && !impl->offscreen)
        transition(list,
                   impl->drawable->backBuffer,
                   D3D12_RESOURCE_STATE_PRESENT,
                   D3D12_RESOURCE_STATE_RENDER_TARGET);

    impl->passBegun = true;

    auto target =
        impl->useMsaa() ? impl->msaa->view : impl->drawable->backBufferView;
    auto hasDepth = impl->depth != nullptr && impl->depth->view.ptr != 0;

    list->OMSetRenderTargets(
        1, &target, FALSE, hasDepth ? &impl->depth->view : nullptr);

    D3D12_VIEWPORT viewport = {};
    viewport.Width = static_cast<float>(impl->drawable->width);
    viewport.Height = static_cast<float>(impl->drawable->height);
    viewport.MaxDepth = 1.0f;
    list->RSSetViewports(1, &viewport);

    D3D12_RECT scissor = {0,
                          0,
                          static_cast<LONG>(impl->drawable->width),
                          static_cast<LONG>(impl->drawable->height)};
    list->RSSetScissorRects(1, &scissor);

    list->OMSetStencilRef(0);

    auto* encoder = new D3D12Encoder {impl->commands, {}};
    impl->timePass(*encoder, descriptor.label);

    if (descriptor.clear)
    {
        const auto& color = descriptor.clearColor;
        const float clearColor[4] = {color.r, color.g, color.b, color.a};
        list->ClearRenderTargetView(target, clearColor, 0, nullptr);
    }

    if (hasDepth && descriptor.depthAction != DepthAction::Resume)
        list->ClearDepthStencilView(impl->depth->view,
                                    depthClearFlags(impl->depth->stencil),
                                    descriptor.clearDepth,
                                    descriptor.clearStencil,
                                    0,
                                    nullptr);

    auto* queries = impl->countOcclusionInto(descriptor);

    return RenderPass(encoder,
                      static_cast<int>(impl->drawable->width),
                      static_cast<int>(impl->drawable->height),
                      queries);
}

RenderPass Frame::beginMultiTargetPass(std::span<const ColorTarget> targets,
                                       const RenderPassDescriptor& descriptor)
{
    if (impl->commands == nullptr || !canRenderInto(targets, descriptor))
        return RenderPass(nullptr);

    auto& context = impl->context();
    auto* list = impl->commands->list.get();

    impl->bindRootState(context, list);

    auto attachments =
        std::array<D3D12_CPU_DESCRIPTOR_HANDLE, maxColorAttachments> {};
    auto* encoder = new D3D12Encoder {impl->commands, {}};

    for (auto index = std::size_t {0}; index < targets.size(); ++index)
    {
        auto* data =
            static_cast<D3D12TextureData*>(targets[index].texture->nativeTexture());

        if (data->isMultisampled())
        {
            if (data->msaaState != D3D12_RESOURCE_STATE_RENDER_TARGET)
            {
                transition(list,
                           data->msaaResource.get(),
                           data->msaaState,
                           D3D12_RESOURCE_STATE_RENDER_TARGET);

                data->msaaState = D3D12_RESOURCE_STATE_RENDER_TARGET;
            }

            encoder->resolveTargets.add(data);
        }
        else
        {
            transitionTextureForUse(
                *impl->commands, *data, D3D12_RESOURCE_STATE_RENDER_TARGET);
        }

        const auto& target = targets[index];
        attachments[index] = d3d12ColorTargetView(
            *data, target.level, target.slice, target.layerCount);

        if (attachments[index].ptr == 0)
        {
            delete encoder;
            return RenderPass(nullptr);
        }
    }

    const auto& firstTarget = targets[0];
    const auto depthFrom = depthSource(targets, descriptor);
    auto* depthOwner =
        static_cast<D3D12TextureData*>(depthFrom.texture->nativeTexture());
    const auto dsv = d3d12DepthTargetView(
        *depthOwner, depthFrom.level, depthFrom.slice, depthFrom.layerCount);
    auto hasDepth = dsv.ptr != 0;

    transitionDepthForUse(list, *depthOwner, D3D12_RESOURCE_STATE_DEPTH_WRITE);

    list->OMSetRenderTargets(static_cast<UINT>(targets.size()),
                             attachments.data(),
                             FALSE,
                             hasDepth ? &dsv : nullptr);

    auto width = levelWidth(*targets[0].texture, firstTarget.level);
    auto height = levelHeight(*targets[0].texture, firstTarget.level);

    D3D12_VIEWPORT viewport = {};
    viewport.Width = static_cast<float>(width);
    viewport.Height = static_cast<float>(height);
    viewport.MaxDepth = 1.0f;
    list->RSSetViewports(1, &viewport);

    D3D12_RECT scissor = {0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
    list->RSSetScissorRects(1, &scissor);

    list->OMSetStencilRef(0);

    impl->timePass(*encoder, descriptor.label);

    for (auto index = std::size_t {0}; index < targets.size(); ++index)
    {
        if (!targets[index].clear)
            continue;

        const auto& color = targets[index].clearColor;
        const float clearColor[4] = {color.r, color.g, color.b, color.a};
        list->ClearRenderTargetView(attachments[index], clearColor, 0, nullptr);
    }

    if (hasDepth && descriptor.depthAction != DepthAction::Resume)
        list->ClearDepthStencilView(dsv,
                                    depthClearFlags(depthOwner->hasStencil()),
                                    descriptor.clearDepth,
                                    descriptor.clearStencil,
                                    0,
                                    nullptr);

    auto* queries = impl->countOcclusionInto(descriptor);

    return RenderPass(encoder, width, height, queries);
}

ComputePass Frame::beginCompute(std::string_view label, DispatchOrder order)
{
    if (impl->commands == nullptr)
        return ComputePass(nullptr, order);

    bindComputeRootState(impl->context(), impl->commands->list.get());

    auto* encoder = new D3D12ComputeEncoder {impl->commands};

    auto& timer = impl->device->frameTimer();
    const auto pass = timer.beginPass(label);

    if (pass >= 0)
    {
        if (auto* heap = static_cast<ID3D12QueryHeap*>(timer.nativeSamples()))
        {
            impl->commands->list->EndQuery(
                heap,
                D3D12_QUERY_TYPE_TIMESTAMP,
                static_cast<UINT>(TimestampQueries::passStart(pass)));

            encoder->queryHeap = heap;
            encoder->endQuery = TimestampQueries::passEnd(pass);
        }
    }

    return ComputePass(encoder, order);
}

bool Frame::isNativeValid() const
{
    return impl->commands != nullptr && impl->drawable != nullptr
           && impl->drawable->backBuffer != nullptr;
}

void Frame::pauseRecording()
{
    if (impl->commands != nullptr)
        impl->context().setOpenRecording(nullptr);
}

void Frame::resumeRecording()
{
    if (impl->commands != nullptr)
        impl->context().setOpenRecording(impl->commands);
}

void* Frame::nativeRecording() const
{
    return impl->commands;
}
} // namespace eacp::GPU
