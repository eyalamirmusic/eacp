#include <eacp/Core/Utils/WinInclude.h>

#include "Texture.h"

#include "../Device/Device.h"
#include "../Windows/D3D12Types.h"
#include "MipChain.h"
#include "TextureShape.h"

#include <cmath>
#include <cstring>

namespace eacp::GPU
{
namespace
{
DXGI_FORMAT toDXGIFormat(TextureFormat format)
{
    switch (format)
    {
        case TextureFormat::RGBA8Unorm:
            return DXGI_FORMAT_R8G8B8A8_UNORM;
        case TextureFormat::BGRA8Unorm:
            return DXGI_FORMAT_B8G8R8A8_UNORM;
        case TextureFormat::R8Unorm:
            return DXGI_FORMAT_R8_UNORM;
        case TextureFormat::RG8Unorm:
            return DXGI_FORMAT_R8G8_UNORM;
        case TextureFormat::RGBA16Float:
            return DXGI_FORMAT_R16G16B16A16_FLOAT;
        case TextureFormat::RGBA32Float:
            return DXGI_FORMAT_R32G32B32A32_FLOAT;
        case TextureFormat::R32Float:
            return DXGI_FORMAT_R32_FLOAT;
        case TextureFormat::R16Float:
            return DXGI_FORMAT_R16_FLOAT;
        case TextureFormat::RG16Float:
            return DXGI_FORMAT_R16G16_FLOAT;
        case TextureFormat::RG32Float:
            return DXGI_FORMAT_R32G32_FLOAT;
        case TextureFormat::R16Unorm:
            return DXGI_FORMAT_R16_UNORM;
        case TextureFormat::R32Uint:
            return DXGI_FORMAT_R32_UINT;
        case TextureFormat::RGBA8UnormSrgb:
            return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        case TextureFormat::BGRA8UnormSrgb:
            return DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
        case TextureFormat::RG16Unorm:
            return DXGI_FORMAT_R16G16_UNORM;
        case TextureFormat::RGBA16Unorm:
            return DXGI_FORMAT_R16G16B16A16_UNORM;
        case TextureFormat::RGB10A2Unorm:
            return DXGI_FORMAT_R10G10B10A2_UNORM;
        case TextureFormat::RG11B10Float:
            return DXGI_FORMAT_R11G11B10_FLOAT;
        case TextureFormat::RGB9E5Float:
            return DXGI_FORMAT_R9G9B9E5_SHAREDEXP;
        case TextureFormat::R8Uint:
            return DXGI_FORMAT_R8_UINT;
        case TextureFormat::RG8Uint:
            return DXGI_FORMAT_R8G8_UINT;
        case TextureFormat::RGBA8Uint:
            return DXGI_FORMAT_R8G8B8A8_UINT;
        case TextureFormat::R16Uint:
            return DXGI_FORMAT_R16_UINT;
        case TextureFormat::RG16Uint:
            return DXGI_FORMAT_R16G16_UINT;
        case TextureFormat::RGBA16Uint:
            return DXGI_FORMAT_R16G16B16A16_UINT;
        case TextureFormat::RG32Uint:
            return DXGI_FORMAT_R32G32_UINT;
        case TextureFormat::RGBA32Uint:
            return DXGI_FORMAT_R32G32B32A32_UINT;
        case TextureFormat::R8Sint:
            return DXGI_FORMAT_R8_SINT;
        case TextureFormat::RG8Sint:
            return DXGI_FORMAT_R8G8_SINT;
        case TextureFormat::RGBA8Sint:
            return DXGI_FORMAT_R8G8B8A8_SINT;
        case TextureFormat::R16Sint:
            return DXGI_FORMAT_R16_SINT;
        case TextureFormat::RG16Sint:
            return DXGI_FORMAT_R16G16_SINT;
        case TextureFormat::RGBA16Sint:
            return DXGI_FORMAT_R16G16B16A16_SINT;
        case TextureFormat::R32Sint:
            return DXGI_FORMAT_R32_SINT;
        case TextureFormat::RG32Sint:
            return DXGI_FORMAT_R32G32_SINT;
        case TextureFormat::RGBA32Sint:
            return DXGI_FORMAT_R32G32B32A32_SINT;
        case TextureFormat::BC1RGBA:
            return DXGI_FORMAT_BC1_UNORM;
        case TextureFormat::BC2RGBA:
            return DXGI_FORMAT_BC2_UNORM;
        case TextureFormat::BC3RGBA:
            return DXGI_FORMAT_BC3_UNORM;
        case TextureFormat::BC7RGBA:
            return DXGI_FORMAT_BC7_UNORM;
        case TextureFormat::BC1RGBASrgb:
            return DXGI_FORMAT_BC1_UNORM_SRGB;
        case TextureFormat::BC2RGBASrgb:
            return DXGI_FORMAT_BC2_UNORM_SRGB;
        case TextureFormat::BC3RGBASrgb:
            return DXGI_FORMAT_BC3_UNORM_SRGB;
        case TextureFormat::BC7RGBASrgb:
            return DXGI_FORMAT_BC7_UNORM_SRGB;
        case TextureFormat::BC4RUnorm:
            return DXGI_FORMAT_BC4_UNORM;
        case TextureFormat::BC4RSnorm:
            return DXGI_FORMAT_BC4_SNORM;
        case TextureFormat::BC5RGUnorm:
            return DXGI_FORMAT_BC5_UNORM;
        case TextureFormat::BC5RGSnorm:
            return DXGI_FORMAT_BC5_SNORM;
        case TextureFormat::BC6HRGBUfloat:
            return DXGI_FORMAT_BC6H_UF16;
    }

    return DXGI_FORMAT_UNKNOWN;
}

} // namespace

DXGI_FORMAT d3d12TextureFormat(TextureFormat format)
{
    return toDXGIFormat(format);
}

namespace
{
bool isLevelZeroOfSliceZero(int level, int slice, int count)
{
    return level == 0 && slice == 0 && count == 1;
}

D3D12_CLEAR_VALUE colorClearValue(DXGI_FORMAT format, const Graphics::Color& color)
{
    D3D12_CLEAR_VALUE value = {};
    value.Format = format;
    value.Color[0] = color.r;
    value.Color[1] = color.g;
    value.Color[2] = color.b;
    value.Color[3] = color.a;
    return value;
}

D3D12_CLEAR_VALUE
depthClearValue(DXGI_FORMAT format, float depth, unsigned char stencil)
{
    D3D12_CLEAR_VALUE value = {};
    value.Format = format;
    value.DepthStencil.Depth = depth;
    value.DepthStencil.Stencil = stencil;
    return value;
}

D3D12_CPU_DESCRIPTOR_HANDLE makeTargetView(
    D3D12TextureData& texture, bool depth, int level, int slice, int count)
{
    for (const auto& view: texture.targetViews)
        if (view.depth == depth && view.level == level && view.slice == slice
            && view.count == count)
            return view.handle;

    auto* device = getD3D12Shared().getDevice();
    auto* resource = depth ? texture.depthResource.get() : texture.resource.get();

    if (device == nullptr || resource == nullptr)
        return {};

    auto view = D3D12SubresourceTargetView {level, slice, count, depth};

    D3D12_DESCRIPTOR_HEAP_DESC heapDesc = {};
    heapDesc.Type =
        depth ? D3D12_DESCRIPTOR_HEAP_TYPE_DSV : D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    heapDesc.NumDescriptors = 1;

    if (FAILED(device->CreateDescriptorHeap(
            &heapDesc, __uuidof(ID3D12DescriptorHeap), view.heap.put_void())))
        return {};

    view.handle = view.heap->GetCPUDescriptorHandleForHeapStart();

    const auto first = static_cast<UINT>(slice);
    const auto size = static_cast<UINT>(count);
    const auto mip = static_cast<UINT>(level);

    if (depth)
    {
        D3D12_DEPTH_STENCIL_VIEW_DESC viewDesc = {};
        viewDesc.Format = depthAttachmentFormat(texture.depthHasStencil);
        viewDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
        viewDesc.Texture2DArray.MipSlice = mip;
        viewDesc.Texture2DArray.FirstArraySlice = first;
        viewDesc.Texture2DArray.ArraySize = size;
        device->CreateDepthStencilView(resource, &viewDesc, view.handle);
    }
    else
    {
        D3D12_RENDER_TARGET_VIEW_DESC viewDesc = {};
        viewDesc.Format = texture.colorFormat;

        if (resource->GetDesc().Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE3D)
        {
            viewDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE3D;
            viewDesc.Texture3D.MipSlice = mip;
            viewDesc.Texture3D.FirstWSlice = first;
            viewDesc.Texture3D.WSize = size;
        }
        else
        {
            viewDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DARRAY;
            viewDesc.Texture2DArray.MipSlice = mip;
            viewDesc.Texture2DArray.FirstArraySlice = first;
            viewDesc.Texture2DArray.ArraySize = size;
        }

        device->CreateRenderTargetView(resource, &viewDesc, view.handle);
    }

    const auto handle = view.handle;
    texture.targetViews.add(std::move(view));
    return handle;
}
} // namespace

D3D12_CPU_DESCRIPTOR_HANDLE
d3d12ColorTargetView(D3D12TextureData& texture, int level, int slice, int count)
{
    if (isLevelZeroOfSliceZero(level, slice, count) || texture.isMultisampled())
        return texture.attachmentView();

    return makeTargetView(texture, false, level, slice, count);
}

D3D12_CPU_DESCRIPTOR_HANDLE
d3d12DepthTargetView(D3D12TextureData& texture, int level, int slice, int count)
{
    if (!texture.hasDepth())
        return {};

    if (isLevelZeroOfSliceZero(level, slice, count) || texture.isMultisampled())
        return texture.dsv;

    return makeTargetView(texture, true, level, slice, count);
}

struct Texture::Native
{
    Native(Device& device,
           const TextureDescriptor& descriptor,
           const void* pixels,
           InitialData initialData)
        : context(getD3D12Context(device))
        , width(descriptor.width)
        , height(descriptor.height)
        , format(descriptor.format)
        , clearDepth(descriptor.clearDepth)
        , clearStencil(descriptor.clearStencil)
    {
        if (!context.isValid())
            return;

        const auto resolved = resolveTextureShape(descriptor, initialData);

        if (!resolved)
            return;

        shape = *resolved;
        levels = shape.levels;

        if (descriptor.renderTarget && descriptor.sampleCount > 1)
        {
            if (!device.supportsSampleCount(descriptor.sampleCount))
                return;

            data.sampleCount = descriptor.sampleCount;
        }

        if (!isRenderableFormat(format)
            && (descriptor.renderTarget || descriptor.computeWrite))
            return;

        if (isCompressedFormat(format) && !device.supportsBlockCompression())
            return;

        D3D12_HEAP_PROPERTIES heap = {};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;

        D3D12_RESOURCE_DESC desc = {};
        desc.Dimension = shape.isVolume() ? D3D12_RESOURCE_DIMENSION_TEXTURE3D
                                          : D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = static_cast<UINT64>(width);
        desc.Height = static_cast<UINT>(height);

        desc.DepthOrArraySize =
            static_cast<UINT16>(shape.isVolume() ? shape.depth : shape.slices());
        desc.MipLevels = static_cast<UINT16>(levels);
        desc.Format = toDXGIFormat(descriptor.format);
        desc.SampleDesc.Count = 1;

        if (descriptor.renderTarget)
            desc.Flags |= D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

        if (descriptor.computeWrite)
        {
            if (!device.supportsComputeWrite(descriptor.format))
                return;

            desc.Flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            computeWrite = true;
        }

        if (levels > 1 && data.sampleCount <= 1
            && device.supportsMipGeneration(descriptor.format))
        {
            desc.Flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            generatesMips = true;
        }

        auto initialState = pixels != nullptr
                                ? D3D12_RESOURCE_STATE_COPY_DEST
                                : D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

        data.state = initialState;

        const auto clearValue = colorClearValue(desc.Format, descriptor.clearColor);

        if (FAILED(context.getDevice()->CreateCommittedResource(
                &heap,
                D3D12_HEAP_FLAG_NONE,
                &desc,
                initialState,
                descriptor.renderTarget ? &clearValue : nullptr,
                __uuidof(ID3D12Resource),
                data.resource.put_void())))
            return;

        if (pixels != nullptr)
            upload(pixels);

        if (data.resource != nullptr)
            createDescriptors(descriptor);
    }

    UINT subresourceIndex(int level, int slice) const
    {
        return static_cast<UINT>(level + slice * levels);
    }

    Native(Device& device, void*)
        : context(getD3D12Context(device))
    {
    }

    ~Native()
    {
        context.freeTextureDescriptor(data.srv);
        context.freeTextureDescriptor(data.uav);
        context.freeTextureDescriptor(data.depthSrv);
        context.freeTextureDescriptor(data.msaaDepthSrv);

        for (auto& slot: data.levelSrvs)
            context.freeTextureDescriptor(slot);

        for (auto& slot: data.levelUavs)
            context.freeTextureDescriptor(slot);

        for (auto& slot: data.arraySrvs)
            context.freeTextureDescriptor(slot);

        for (auto& slot: data.depthSliceSrvs)
            context.freeTextureDescriptor(slot);

        for (auto& view: data.targetViews)
            context.deferRelease(std::move(view.heap));
        context.deferRelease(std::move(data.rtvHeap));
        context.deferRelease(std::move(data.msaaRtvHeap));
        context.deferRelease(std::move(data.dsvHeap));
        context.deferRelease(std::move(data.resolvedDsvHeap));
        context.deferRelease(std::move(data.depthResource));
        context.deferRelease(std::move(data.resolvedDepthResource));
        context.deferRelease(std::move(data.msaaResource));
        context.deferRelease(std::move(data.resource));
    }

    // The resource must already be in COPY_DEST. Returns false on a staging
    // failure, having recorded nothing.
    bool copyPixels(CommandContext* commands, const SubresourceUpload& upload)
    {
        auto regionDesc = data.resource->GetDesc();

        // Footprints at the *region's* size, one level and one slice: this
        // describes the staging side, a flat box of pixels.
        regionDesc.Width = static_cast<UINT64>(upload.width);
        regionDesc.Height = static_cast<UINT>(upload.height);
        regionDesc.MipLevels = 1;
        regionDesc.DepthOrArraySize =
            static_cast<UINT16>(shape.isVolume() ? upload.depth : 1);

        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint = {};
        UINT rows = 0;
        UINT64 rowBytes = 0;
        UINT64 totalBytes = 0;
        context.getDevice()->GetCopyableFootprints(
            &regionDesc, 0, 1, 0, &footprint, &rows, &rowBytes, &totalBytes);

        auto* staging = context.acquireStagingBuffer(*commands, totalBytes);

        if (staging == nullptr)
            return false;

        void* mapped = nullptr;
        const D3D12_RANGE noRead = {0, 0};

        if (FAILED(staging->Map(0, &noRead, &mapped)))
            return false;

        const auto copyBytes = static_cast<std::size_t>(rowBytes);
        const auto rowPitch = static_cast<std::size_t>(footprint.Footprint.RowPitch);
        const auto* source = static_cast<const unsigned char*>(upload.pixels);

        for (auto image = 0; image < upload.depth; ++image)
            for (auto row = UINT {0}; row < rows; ++row)
                std::memcpy(
                    static_cast<unsigned char*>(mapped)
                        + (static_cast<std::size_t>(image) * rows + row) * rowPitch,
                    source
                        + static_cast<std::size_t>(image)
                              * static_cast<std::size_t>(upload.bytesPerImage)
                        + static_cast<std::size_t>(row)
                              * static_cast<std::size_t>(upload.bytesPerRow),
                    copyBytes);

        staging->Unmap(0, nullptr);

        D3D12_TEXTURE_COPY_LOCATION destination = {};
        destination.pResource = data.resource.get();
        destination.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        destination.SubresourceIndex = subresourceIndex(upload.level, upload.slice);

        D3D12_TEXTURE_COPY_LOCATION sourceLocation = {};
        sourceLocation.pResource = staging;
        sourceLocation.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        sourceLocation.PlacedFootprint = footprint;

        commands->list->CopyTextureRegion(&destination,
                                          static_cast<UINT>(upload.x),
                                          static_cast<UINT>(upload.y),
                                          static_cast<UINT>(upload.z),
                                          &sourceLocation,
                                          nullptr);

        // The staging pool owns the buffer until this recording's fence passes.
        return true;
    }

    void upload(const void* pixels)
    {
        const auto plan = planWholeUpload(shape, format, pixels, 0);

        if (!plan.valid)
        {
            data.resource = nullptr;
            return;
        }

        auto* commands = context.acquire();

        if (commands == nullptr)
        {
            data.resource = nullptr;
            return;
        }

        if (!recordUploads(commands, plan.uploads))
        {
            context.discard(commands);
            data.resource = nullptr;
            return;
        }

        transitionTextureForUse(
            commands->list.get(), data, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        context.submit(commands);
    }

    bool recordUploads(CommandContext* commands,
                       const Vector<SubresourceUpload>& uploads)
    {
        for (const auto& each: uploads)
            if (!copyPixels(commands, each))
                return false;

        return true;
    }

    void submitUploads(const Vector<SubresourceUpload>& uploads)
    {
        if (data.resource == nullptr || uploads.empty() || !context.isValid())
            return;

        auto* commands = context.acquire();

        if (commands == nullptr)
            return;

        const auto stateBefore = data.state;

        transitionTextureForUse(
            commands->list.get(), data, D3D12_RESOURCE_STATE_COPY_DEST);

        if (!recordUploads(commands, uploads))
        {
            data.state = stateBefore;
            context.discard(commands);
            return;
        }

        transitionTextureForUse(
            commands->list.get(), data, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        context.submit(commands);
    }

    void update(const void* pixels, int bytesPerRow)
    {
        const auto plan = planWholeUpload(shape, format, pixels, bytesPerRow);

        if (plan.valid)
            submitUploads(plan.uploads);
    }

    bool takesLevelZeroRegions() const
    {
        return shape.kind == TextureType::TwoD && !isCompressedFormat(format);
    }

    static TextureRegion levelZeroRegion(
        int x, int y, int regionWidth, int regionHeight, int bytesPerRow)
    {
        auto region = TextureRegion {};
        region.origin = {x, y, 0};
        region.size = {regionWidth, regionHeight, 1};
        region.bytesPerRow = bytesPerRow;
        return region;
    }

    void updateRegion(int x,
                      int y,
                      int regionWidth,
                      int regionHeight,
                      const void* pixels,
                      int bytesPerRow)
    {
        if (regionWidth <= 0 || regionHeight <= 0 || !takesLevelZeroRegions())
            return;

        update(levelZeroRegion(x, y, regionWidth, regionHeight, bytesPerRow),
               pixels);
    }

    void update(const TextureRegion& region, const void* pixels)
    {
        if (auto upload = planRegionUpload(shape, format, region, pixels))
            submitUploads(Vector<SubresourceUpload> {*upload});
    }

    void readRegion(int x,
                    int y,
                    int regionWidth,
                    int regionHeight,
                    void* dst,
                    int bytesPerRow) const
    {
        if (regionWidth <= 0 || regionHeight <= 0 || !takesLevelZeroRegions())
            return;

        read(levelZeroRegion(x, y, regionWidth, regionHeight, bytesPerRow), dst);
    }

    void read(const TextureRegion& region, void* dst) const
    {
        if (data.resource == nullptr || !context.isValid())
            return;

        const auto plan = planRegionRead(shape, format, region, dst);

        if (!plan)
            return;

        const auto wholeCopy = getD3D12Shared().getDriverQuirks().noBoxedTextureCopy;
        const auto copyWidth =
            wholeCopy ? shape.levelWidth(plan->level) : plan->width;
        const auto copyHeight =
            wholeCopy ? shape.levelHeight(plan->level) : plan->height;
        const auto copyDepth =
            wholeCopy ? shape.levelDepth(plan->level) : plan->depth;

        auto copyDesc = data.resource->GetDesc();
        copyDesc.Width = static_cast<UINT64>(copyWidth);
        copyDesc.Height = static_cast<UINT>(copyHeight);
        copyDesc.MipLevels = 1;
        copyDesc.DepthOrArraySize =
            static_cast<UINT16>(shape.isVolume() ? copyDepth : 1);

        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint = {};
        UINT rows = 0;
        UINT64 rowBytes = 0;
        UINT64 totalBytes = 0;
        context.getDevice()->GetCopyableFootprints(
            &copyDesc, 0, 1, 0, &footprint, &rows, &rowBytes, &totalBytes);

        auto* commands = context.acquire();

        if (commands == nullptr)
            return;

        auto* staging = context.acquireReadbackBuffer(*commands, totalBytes);

        if (staging == nullptr)
        {
            context.discard(commands);
            return;
        }

        transitionTextureForUse(
            commands->list.get(), data, D3D12_RESOURCE_STATE_COPY_SOURCE);

        D3D12_TEXTURE_COPY_LOCATION destination = {};
        destination.pResource = staging;
        destination.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        destination.PlacedFootprint = footprint;

        D3D12_TEXTURE_COPY_LOCATION source = {};
        source.pResource = data.resource.get();
        source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        source.SubresourceIndex = subresourceIndex(plan->level, plan->slice);

        D3D12_BOX box = {};
        box.left = static_cast<UINT>(plan->x);
        box.top = static_cast<UINT>(plan->y);
        box.front = static_cast<UINT>(plan->z);
        box.right = static_cast<UINT>(plan->x + plan->width);
        box.bottom = static_cast<UINT>(plan->y + plan->height);
        box.back = static_cast<UINT>(plan->z + plan->depth);

        commands->list->CopyTextureRegion(
            &destination, 0, 0, 0, &source, wholeCopy ? nullptr : &box);

        transitionTextureForUse(
            commands->list.get(), data, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

        context.waitFor(context.submit(commands));

        void* mapped = nullptr;
        const D3D12_RANGE readRange = {0, static_cast<SIZE_T>(totalBytes)};

        if (FAILED(staging->Map(0, &readRange, &mapped)) || mapped == nullptr)
            return;

        const auto texelBytes =
            static_cast<std::size_t>(rowBytes) / static_cast<std::size_t>(copyWidth);
        const auto regionRowBytes =
            texelBytes * static_cast<std::size_t>(plan->width);
        const auto rowPitch = static_cast<std::size_t>(footprint.Footprint.RowPitch);
        const auto imagePitch = rowPitch * rows;

        const auto skipImages = wholeCopy ? static_cast<std::size_t>(plan->z) : 0;
        const auto skipRows = wholeCopy ? static_cast<std::size_t>(plan->y) : 0;
        const auto skipBytes =
            wholeCopy ? texelBytes * static_cast<std::size_t>(plan->x) : 0;

        auto* out = static_cast<unsigned char*>(dst);
        const auto* in = static_cast<const unsigned char*>(mapped) + skipBytes;

        for (auto image = std::size_t {0};
             image < static_cast<std::size_t>(plan->depth);
             ++image)
            for (auto row = std::size_t {0};
                 row < static_cast<std::size_t>(plan->height);
                 ++row)
                std::memcpy(
                    out + image * static_cast<std::size_t>(plan->bytesPerImage)
                        + row * static_cast<std::size_t>(plan->bytesPerRow),
                    in + (image + skipImages) * imagePitch
                        + (row + skipRows) * rowPitch,
                    regionRowBytes);

        const D3D12_RANGE noWrite = {0, 0};
        staging->Unmap(0, &noWrite);
    }

    void createRenderTargetView(const TextureDescriptor& descriptor)
    {
        D3D12_DESCRIPTOR_HEAP_DESC heapDesc = {};
        heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        heapDesc.NumDescriptors = 1;

        if (FAILED(context.getDevice()->CreateDescriptorHeap(
                &heapDesc, __uuidof(ID3D12DescriptorHeap), data.rtvHeap.put_void())))
            return;

        D3D12_RENDER_TARGET_VIEW_DESC viewDesc = {};
        viewDesc.Format = toDXGIFormat(descriptor.format);
        viewDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;

        if (shape.isVolume())
        {
            viewDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE3D;
            viewDesc.Texture3D.WSize = 1;
        }
        else if (shape.kind != TextureType::TwoD)
        {
            viewDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DARRAY;
            viewDesc.Texture2DArray.ArraySize = 1;
        }

        auto handle = data.rtvHeap->GetCPUDescriptorHandleForHeapStart();
        context.getDevice()->CreateRenderTargetView(
            data.resource.get(), &viewDesc, handle);

        data.rtv = handle;
        data.colorFormat = viewDesc.Format;
    }

    // Rests in RENDER_TARGET; each pass's resolve steps it to RESOLVE_SOURCE and
    // back.
    void createMultisampleTarget(const TextureDescriptor& descriptor)
    {
        D3D12_HEAP_PROPERTIES heap = {};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;

        D3D12_RESOURCE_DESC desc = {};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = static_cast<UINT64>(width);
        desc.Height = static_cast<UINT>(height);
        desc.DepthOrArraySize = 1;
        desc.MipLevels = 1;
        desc.Format = toDXGIFormat(descriptor.format);
        desc.SampleDesc.Count = static_cast<UINT>(data.sampleCount);
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

        const auto clearValue = colorClearValue(desc.Format, descriptor.clearColor);

        if (FAILED(context.getDevice()->CreateCommittedResource(
                &heap,
                D3D12_HEAP_FLAG_NONE,
                &desc,
                D3D12_RESOURCE_STATE_RENDER_TARGET,
                &clearValue,
                __uuidof(ID3D12Resource),
                data.msaaResource.put_void())))
            return;

        D3D12_DESCRIPTOR_HEAP_DESC heapDesc = {};
        heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        heapDesc.NumDescriptors = 1;

        if (FAILED(context.getDevice()->CreateDescriptorHeap(
                &heapDesc,
                __uuidof(ID3D12DescriptorHeap),
                data.msaaRtvHeap.put_void())))
        {
            data.msaaResource = nullptr;
            return;
        }

        D3D12_RENDER_TARGET_VIEW_DESC viewDesc = {};
        viewDesc.Format = desc.Format;
        viewDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DMS;

        auto handle = data.msaaRtvHeap->GetCPUDescriptorHandleForHeapStart();
        context.getDevice()->CreateRenderTargetView(
            data.msaaResource.get(), &viewDesc, handle);

        data.msaaRtv = handle;
        data.msaaState = D3D12_RESOURCE_STATE_RENDER_TARGET;
    }

    // Rests in DEPTH_WRITE; only a sampleable buffer's state moves.
    void createDepthBuffer(bool withStencil, bool sampleable)
    {
        const auto attachmentFormat = depthAttachmentFormat(withStencil);

        D3D12_HEAP_PROPERTIES heap = {};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;

        D3D12_RESOURCE_DESC desc = {};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = static_cast<UINT64>(width);
        desc.Height = static_cast<UINT>(height);
        desc.DepthOrArraySize = static_cast<UINT16>(shape.slices());
        desc.MipLevels = static_cast<UINT16>(levels);
        const auto multisampled = data.sampleCount > 1;
        const auto readByShader =
            !multisampled || getD3D12Shared().getDriverQuirks().noDepthResolve;

        desc.Format = depthResourceFormat(withStencil, sampleable && readByShader);
        desc.SampleDesc.Count = static_cast<UINT>(data.sampleCount);
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

        const auto clearValue =
            depthClearValue(attachmentFormat, clearDepth, clearStencil);

        if (FAILED(context.getDevice()->CreateCommittedResource(
                &heap,
                D3D12_HEAP_FLAG_NONE,
                &desc,
                D3D12_RESOURCE_STATE_DEPTH_WRITE,
                &clearValue,
                __uuidof(ID3D12Resource),
                data.depthResource.put_void())))
            return;

        D3D12_DESCRIPTOR_HEAP_DESC heapDesc = {};
        heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        heapDesc.NumDescriptors = 1;

        if (FAILED(context.getDevice()->CreateDescriptorHeap(
                &heapDesc, __uuidof(ID3D12DescriptorHeap), data.dsvHeap.put_void())))
        {
            data.depthResource = nullptr;
            return;
        }

        D3D12_DEPTH_STENCIL_VIEW_DESC viewDesc = {};
        viewDesc.Format = attachmentFormat;
        viewDesc.ViewDimension = multisampled ? D3D12_DSV_DIMENSION_TEXTURE2DMS
                                              : D3D12_DSV_DIMENSION_TEXTURE2D;

        if (shape.kind != TextureType::TwoD)
        {
            viewDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
            viewDesc.Texture2DArray.ArraySize = 1;
        }

        auto handle = data.dsvHeap->GetCPUDescriptorHandleForHeapStart();
        context.getDevice()->CreateDepthStencilView(
            data.depthResource.get(), &viewDesc, handle);

        data.dsv = handle;
        data.depthHasStencil = withStencil;
        data.depthState = D3D12_RESOURCE_STATE_DEPTH_WRITE;
        data.msaaDepthState = D3D12_RESOURCE_STATE_DEPTH_WRITE;

        if (!sampleable)
            return;

        if (multisampled && !createResolvedDepthBuffer(withStencil))
            return;

        if (multisampled && getD3D12Shared().getDriverQuirks().noDepthResolve
            && !createShaderResolveViews(withStencil))
            return;

        createDepthShaderResourceView(withStencil);
    }

    bool createShaderResolveViews(bool withStencil)
    {
        D3D12_DESCRIPTOR_HEAP_DESC heapDesc = {};
        heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        heapDesc.NumDescriptors = 1;

        if (FAILED(context.getDevice()->CreateDescriptorHeap(
                &heapDesc,
                __uuidof(ID3D12DescriptorHeap),
                data.resolvedDsvHeap.put_void())))
            return false;

        D3D12_DEPTH_STENCIL_VIEW_DESC dsvDesc = {};
        dsvDesc.Format = depthAttachmentFormat(withStencil);
        dsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;

        data.resolvedDsv =
            data.resolvedDsvHeap->GetCPUDescriptorHandleForHeapStart();
        context.getDevice()->CreateDepthStencilView(
            data.resolvedDepthResource.get(), &dsvDesc, data.resolvedDsv);

        data.msaaDepthSrv = context.allocateTextureDescriptor();

        if (data.msaaDepthSrv.cpu.ptr == 0)
            return false;

        D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
        srvDesc.Format = depthShaderResourceFormat(withStencil);
        srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DMS;
        srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;

        context.getDevice()->CreateShaderResourceView(
            data.depthResource.get(), &srvDesc, data.msaaDepthSrv.cpu);
        return true;
    }

    bool createResolvedDepthBuffer(bool withStencil)
    {
        D3D12_HEAP_PROPERTIES heap = {};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;

        D3D12_RESOURCE_DESC desc = {};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = static_cast<UINT64>(width);
        desc.Height = static_cast<UINT>(height);
        desc.DepthOrArraySize = 1;
        desc.MipLevels = 1;
        desc.Format = depthResourceFormat(withStencil, true);
        desc.SampleDesc.Count = 1;
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

        const auto clearValue = depthClearValue(
            depthAttachmentFormat(withStencil), clearDepth, clearStencil);

        return SUCCEEDED(context.getDevice()->CreateCommittedResource(
            &heap,
            D3D12_HEAP_FLAG_NONE,
            &desc,
            D3D12_RESOURCE_STATE_DEPTH_WRITE,
            &clearValue,
            __uuidof(ID3D12Resource),
            data.resolvedDepthResource.put_void()));
    }

    void createDepthShaderResourceView(bool withStencil)
    {
        data.depthSrv = context.allocateTextureDescriptor();

        if (data.depthSrv.cpu.ptr == 0)
            return;

        D3D12_SHADER_RESOURCE_VIEW_DESC viewDesc = {};
        viewDesc.Format = depthShaderResourceFormat(withStencil);
        viewDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        viewDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        viewDesc.Texture2D.MipLevels = 1;

        if (shape.kind == TextureType::Cube)
        {
            viewDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
            viewDesc.TextureCube.MipLevels = 1;
        }
        else if (shape.kind == TextureType::CubeArray)
        {
            viewDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
            viewDesc.TextureCubeArray.MipLevels = 1;
            viewDesc.TextureCubeArray.NumCubes = static_cast<UINT>(shape.layers);
        }
        else if (shape.kind != TextureType::TwoD)
        {
            viewDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
            viewDesc.Texture2DArray.MipLevels = 1;
            viewDesc.Texture2DArray.ArraySize = static_cast<UINT>(shape.slices());
        }

        context.getDevice()->CreateShaderResourceView(
            data.sampledDepthResource(), &viewDesc, data.depthSrv.cpu);

        if (shape.kind != TextureType::TwoD)
            createDepthSliceViews(viewDesc.Format);
    }

    void createDepthSliceViews(DXGI_FORMAT viewFormat)
    {
        for (auto slice = 0; slice < shape.slices(); ++slice)
        {
            auto read = context.allocateTextureDescriptor();

            if (read.cpu.ptr != 0)
            {
                D3D12_SHADER_RESOURCE_VIEW_DESC viewDesc = {};
                viewDesc.Format = viewFormat;
                viewDesc.Shader4ComponentMapping =
                    D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                viewDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
                viewDesc.Texture2DArray.MipLevels = 1;
                viewDesc.Texture2DArray.FirstArraySlice = static_cast<UINT>(slice);
                viewDesc.Texture2DArray.ArraySize = 1;

                context.getDevice()->CreateShaderResourceView(
                    data.sampledDepthResource(), &viewDesc, read.cpu);
            }

            data.depthSliceSrvs.add(read);
        }
    }

    void createUnorderedAccessView(const TextureDescriptor& descriptor)
    {
        data.uav = context.allocateTextureDescriptor();

        if (data.uav.cpu.ptr == 0)
        {
            computeWrite = false;
            return;
        }

        const auto viewDesc =
            describeUnorderedAccess(toDXGIFormat(descriptor.format), 0);

        context.getDevice()->CreateUnorderedAccessView(
            data.resource.get(), nullptr, &viewDesc, data.uav.cpu);
    }

    D3D12_UNORDERED_ACCESS_VIEW_DESC describeUnorderedAccess(DXGI_FORMAT viewFormat,
                                                             int level) const
    {
        D3D12_UNORDERED_ACCESS_VIEW_DESC viewDesc = {};
        viewDesc.Format = viewFormat;

        if (shape.isVolume())
        {
            viewDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE3D;
            viewDesc.Texture3D.MipSlice = static_cast<UINT>(level);
            viewDesc.Texture3D.WSize = static_cast<UINT>(shape.levelDepth(level));
        }
        else if (shape.kind != TextureType::TwoD)
        {
            viewDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
            viewDesc.Texture2DArray.MipSlice = static_cast<UINT>(level);
            viewDesc.Texture2DArray.ArraySize = static_cast<UINT>(shape.slices());
        }
        else
        {
            viewDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            viewDesc.Texture2D.MipSlice = static_cast<UINT>(level);
        }

        return viewDesc;
    }

    D3D12_SHADER_RESOURCE_VIEW_DESC describeShaderResource(DXGI_FORMAT viewFormat,
                                                           int level,
                                                           int levelCount) const
    {
        D3D12_SHADER_RESOURCE_VIEW_DESC viewDesc = {};
        viewDesc.Format = viewFormat;
        viewDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;

        const auto mostDetailed = static_cast<UINT>(level);
        const auto count = static_cast<UINT>(levelCount);

        switch (shape.kind)
        {
            case TextureType::TwoD:
                viewDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                viewDesc.Texture2D.MostDetailedMip = mostDetailed;
                viewDesc.Texture2D.MipLevels = count;
                break;

            case TextureType::Cube:
                viewDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
                viewDesc.TextureCube.MostDetailedMip = mostDetailed;
                viewDesc.TextureCube.MipLevels = count;
                break;

            case TextureType::TwoDArray:
                viewDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
                viewDesc.Texture2DArray.MostDetailedMip = mostDetailed;
                viewDesc.Texture2DArray.MipLevels = count;
                viewDesc.Texture2DArray.ArraySize = static_cast<UINT>(shape.layers);
                break;

            case TextureType::CubeArray:
                viewDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
                viewDesc.TextureCubeArray.MostDetailedMip = mostDetailed;
                viewDesc.TextureCubeArray.MipLevels = count;
                viewDesc.TextureCubeArray.NumCubes = static_cast<UINT>(shape.layers);
                break;

            case TextureType::ThreeD:
                viewDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
                viewDesc.Texture3D.MostDetailedMip = mostDetailed;
                viewDesc.Texture3D.MipLevels = count;
                break;
        }

        return viewDesc;
    }

    void createLevelViews(DXGI_FORMAT viewFormat)
    {
        for (auto level = 0; level < levels; ++level)
        {
            auto read = context.allocateTextureDescriptor();

            if (read.cpu.ptr != 0)
            {
                const auto readDesc = describeShaderResource(viewFormat, level, 1);
                context.getDevice()->CreateShaderResourceView(
                    data.resource.get(), &readDesc, read.cpu);
            }

            data.levelSrvs.add(read);

            if (!computeWrite && !generatesMips)
                continue;

            auto write = context.allocateTextureDescriptor();

            if (write.cpu.ptr != 0)
            {
                const auto writeDesc = describeUnorderedAccess(viewFormat, level);
                context.getDevice()->CreateUnorderedAccessView(
                    data.resource.get(), nullptr, &writeDesc, write.cpu);
            }

            data.levelUavs.add(write);
        }
    }

    void createArrayViews(DXGI_FORMAT viewFormat)
    {
        for (auto level = 0; level < levels; ++level)
        {
            auto read = context.allocateTextureDescriptor();

            if (read.cpu.ptr != 0)
            {
                D3D12_SHADER_RESOURCE_VIEW_DESC viewDesc = {};
                viewDesc.Format = viewFormat;
                viewDesc.Shader4ComponentMapping =
                    D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                viewDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
                viewDesc.Texture2DArray.MostDetailedMip = static_cast<UINT>(level);
                viewDesc.Texture2DArray.MipLevels = 1;
                viewDesc.Texture2DArray.ArraySize =
                    static_cast<UINT>(shape.slices());

                context.getDevice()->CreateShaderResourceView(
                    data.resource.get(), &viewDesc, read.cpu);
            }

            data.arraySrvs.add(read);
        }
    }

    void createDescriptors(const TextureDescriptor& descriptor)
    {
        if (descriptor.renderTarget)
            createRenderTargetView(descriptor);

        if (data.sampleCount > 1 && data.rtv.ptr != 0)
        {
            createMultisampleTarget(descriptor);

            if (!data.isMultisampled())
            {
                data.resource = nullptr;
                return;
            }
        }

        if (descriptor.renderTarget
            && (descriptor.depth || descriptor.stencil || descriptor.sampleableDepth)
            && data.rtv.ptr != 0)
            createDepthBuffer(descriptor.stencil, descriptor.sampleableDepth);

        if (computeWrite)
            createUnorderedAccessView(descriptor);

        data.srv = context.allocateTextureDescriptor();

        if (data.srv.cpu.ptr == 0)
            return;

        const auto viewDesc =
            describeShaderResource(toDXGIFormat(descriptor.format), 0, levels);

        context.getDevice()->CreateShaderResourceView(
            data.resource.get(), &viewDesc, data.srv.cpu);

        if (levels > 1 && (computeWrite || descriptor.renderTarget || generatesMips))
            createLevelViews(toDXGIFormat(descriptor.format));

        if (shape.kind == TextureType::Cube || shape.kind == TextureType::CubeArray)
            createArrayViews(toDXGIFormat(descriptor.format));
    }

    // Outlives the texture: its descriptor slots go back to the context's heaps.
    D3D12Context& context;

    int width = 0;
    int height = 0;
    TextureFormat format = TextureFormat::RGBA8Unorm;
    float clearDepth = 1.f;
    unsigned char clearStencil = 0;
    TextureShape shape;
    int levels = 1;
    bool computeWrite = false;
    bool generatesMips = false;
    mutable D3D12TextureData data;
};

Texture::Texture(Device& device,
                 const TextureDescriptor& descriptor,
                 const void* pixels)
    : impl(device,
           descriptor,
           pixels,
           pixels != nullptr ? InitialData::Pixels : InitialData::None)
{
}

Texture::Texture(Device& device,
                 const TextureDescriptor& descriptor,
                 std::span<const TextureSubresource> subresources)
    : impl(device, descriptor, nullptr, InitialData::Subresources)
{
    if (!isValid())
        return;

    const auto plan =
        planSubresourceUploads(impl->shape, impl->format, subresources);

    if (!plan.valid)
    {
        impl->context.deferRelease(std::move(impl->data.resource));
        return;
    }

    impl->submitUploads(plan.uploads);
}

Texture::Texture(Device& device, void* nativePixelBuffer)
    : impl(device, nativePixelBuffer)
{
}

void Texture::update(const void* pixels, int bytesPerRow)
{
    if (bytesPerRow < 0)
        return;

    impl->update(pixels, bytesPerRow);
}

void Texture::update(const Graphics::Rect& region,
                     const void* pixels,
                     int bytesPerRow)
{
    if (bytesPerRow < 0)
        return;

    impl->updateRegion(static_cast<int>(std::lround(region.x)),
                       static_cast<int>(std::lround(region.y)),
                       static_cast<int>(std::lround(region.w)),
                       static_cast<int>(std::lround(region.h)),
                       pixels,
                       bytesPerRow);
}

void Texture::updateSubresource(const TextureRegion& region, const void* pixels)
{
    impl->update(region, pixels);
}

void Texture::read(void* dst, int bytesPerRow) const
{
    if (bytesPerRow < 0)
        return;

    impl->readRegion(0, 0, impl->width, impl->height, dst, bytesPerRow);
}

void Texture::read(const Graphics::Rect& region, void* dst, int bytesPerRow) const
{
    if (bytesPerRow < 0)
        return;

    impl->readRegion(static_cast<int>(std::lround(region.x)),
                     static_cast<int>(std::lround(region.y)),
                     static_cast<int>(std::lround(region.w)),
                     static_cast<int>(std::lround(region.h)),
                     dst,
                     bytesPerRow);
}

void Texture::readSubresource(const TextureRegion& region, void* dst) const
{
    impl->read(region, dst);
}

TextureType Texture::kind() const
{
    return impl->shape.kind;
}

int Texture::arrayLength() const
{
    return impl->shape.layers;
}

int Texture::volumeDepth() const
{
    return impl->shape.depth;
}

int Texture::slices() const
{
    return impl->shape.slices();
}

void* Texture::nativeSubresourceView(int, int, int, int) const
{
    return nullptr;
}

void* Texture::nativeLevelView(int) const
{
    return nullptr;
}

void* Texture::nativeArrayView(int) const
{
    return nullptr;
}

void* Texture::nativeDepthSliceView(int) const
{
    return nullptr;
}

int Texture::width() const
{
    return impl->width;
}

int Texture::height() const
{
    return impl->height;
}

TextureFormat Texture::format() const
{
    return impl->format;
}

bool Texture::isValid() const
{
    return impl->data.resource != nullptr && impl->data.srv.cpu.ptr != 0;
}

int Texture::mipLevels() const
{
    return impl->levels;
}

bool Texture::isRenderTarget() const
{
    return isValid() && impl->data.isRenderTarget();
}

bool Texture::isCube() const
{
    return isValid() && impl->shape.kind == TextureType::Cube;
}

bool Texture::isComputeWritable() const
{
    return isValid() && impl->data.isComputeWritable();
}

bool Texture::hasDepth() const
{
    return isValid() && impl->data.hasDepth();
}

bool Texture::hasStencil() const
{
    return isValid() && impl->data.hasStencil();
}

bool Texture::hasSampleableDepth() const
{
    return isValid() && impl->data.hasSampleableDepth();
}

int Texture::sampleCount() const
{
    return isValid() ? impl->data.sampleCount : 1;
}

void* Texture::nativeTexture() const
{
    return const_cast<D3D12TextureData*>(&impl->data);
}

void* Texture::nativeReadView() const
{
    return const_cast<D3D12TextureData*>(&impl->data);
}

void* Texture::nativeDepthTexture() const
{
    return nullptr;
}

void* Texture::nativeMultisampleTexture() const
{
    return nullptr;
}

void* Texture::nativeResolvedDepthTexture() const
{
    return nullptr;
}
} // namespace eacp::GPU
