#include <eacp/Core/Utils/WinInclude.h>

#include "Device.h"

#include "../Shader/Dxc.h"
#include "../Shader/PrecompiledShaders.h"
#include "../Windows/D3D12Context.h"
#include "../Windows/D3D12Types.h"

#include <eacp/Core/Utils/Singleton.h>

#include <algorithm>
#include <memory>
#include <vector>

namespace eacp::GPU
{
namespace
{
D3D12_TEXTURE_ADDRESS_MODE toD3D12AddressMode(SamplerAddressMode mode)
{
    switch (mode)
    {
        case SamplerAddressMode::ClampToEdge:
            return D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        case SamplerAddressMode::Repeat:
            return D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        case SamplerAddressMode::MirrorRepeat:
            return D3D12_TEXTURE_ADDRESS_MODE_MIRROR;
        case SamplerAddressMode::ClampToBorder:
            return D3D12_TEXTURE_ADDRESS_MODE_BORDER;
    }

    return D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
}

D3D12_COMPARISON_FUNC toD3D12Comparison(CompareFunction compare)
{
    switch (compare)
    {
        case CompareFunction::Never:
            return D3D12_COMPARISON_FUNC_NEVER;
        case CompareFunction::Less:
            return D3D12_COMPARISON_FUNC_LESS;
        case CompareFunction::LessEqual:
            return D3D12_COMPARISON_FUNC_LESS_EQUAL;
        case CompareFunction::Equal:
            return D3D12_COMPARISON_FUNC_EQUAL;
        case CompareFunction::NotEqual:
            return D3D12_COMPARISON_FUNC_NOT_EQUAL;
        case CompareFunction::GreaterEqual:
            return D3D12_COMPARISON_FUNC_GREATER_EQUAL;
        case CompareFunction::Greater:
            return D3D12_COMPARISON_FUNC_GREATER;
        case CompareFunction::Always:
            return D3D12_COMPARISON_FUNC_ALWAYS;
    }

    return D3D12_COMPARISON_FUNC_NEVER;
}

D3D12_FILTER_TYPE toD3D12FilterType(SamplerFilter filter)
{
    return filter == SamplerFilter::Linear ? D3D12_FILTER_TYPE_LINEAR
                                           : D3D12_FILTER_TYPE_POINT;
}

D3D12_FILTER toD3D12Filter(const SamplerDescriptor& descriptor)
{
    const auto reduction = descriptor.compare
                               ? D3D12_FILTER_REDUCTION_TYPE_COMPARISON
                               : D3D12_FILTER_REDUCTION_TYPE_STANDARD;

    if (descriptor.maxAnisotropy > 1 && descriptor.isFullyLinear())
        return static_cast<D3D12_FILTER>(D3D12_ENCODE_ANISOTROPIC_FILTER(reduction));

    const auto mip = descriptor.mipFilter == SamplerMipFilter::Linear
                         ? D3D12_FILTER_TYPE_LINEAR
                         : D3D12_FILTER_TYPE_POINT;

    return static_cast<D3D12_FILTER>(
        D3D12_ENCODE_BASIC_FILTER(toD3D12FilterType(descriptor.minFilter),
                                  toD3D12FilterType(descriptor.magFilter),
                                  mip,
                                  reduction));
}

void setBorderColor(D3D12_SAMPLER_DESC& desc, SamplerBorderColor color)
{
    const auto white = color == SamplerBorderColor::OpaqueWhite ? 1.f : 0.f;
    const auto alpha = color == SamplerBorderColor::TransparentBlack ? 0.f : 1.f;

    desc.BorderColor[0] = white;
    desc.BorderColor[1] = white;
    desc.BorderColor[2] = white;
    desc.BorderColor[3] = alpha;
}

D3D12_SAMPLER_DESC toD3D12SamplerDesc(const SamplerDescriptor& descriptor)
{
    const auto mipmapped = descriptor.mipFilter != SamplerMipFilter::None;

    D3D12_SAMPLER_DESC desc = {};
    desc.Filter = toD3D12Filter(descriptor);
    desc.AddressU = toD3D12AddressMode(descriptor.addressU);
    desc.AddressV = toD3D12AddressMode(descriptor.addressV);
    desc.AddressW = toD3D12AddressMode(descriptor.addressW);
    desc.MaxAnisotropy =
        static_cast<UINT>(std::clamp(descriptor.maxAnisotropy, 1, 16));
    desc.ComparisonFunc = descriptor.compare ? toD3D12Comparison(*descriptor.compare)
                                             : D3D12_COMPARISON_FUNC_NEVER;
    desc.MinLOD = mipmapped ? descriptor.lodMinClamp : 0.f;
    desc.MaxLOD = mipmapped ? descriptor.lodMaxClamp : 0.f;
    setBorderColor(desc, descriptor.borderColor);
    return desc;
}
} // namespace

struct Device::Native
{
    mutable D3D12Context context;

    // Live as long as the context; a Sampler handle points at one of these.
    std::vector<std::unique_ptr<D3D12SamplerData>> samplers;
};

Device::Device()
    : impl()
{
}

namespace
{
ReleasableShared<Device>& sharedDeviceHolder()
{
    return Singleton::getImmortal<ReleasableShared<Device>>();
}
} // namespace

Device& Device::shared()
{
    // Owned by the main thread whichever thread asked for it first.
    return sharedDeviceHolder().get(
        [](std::optional<Device>& device)
        {
            device.emplace();
            device->followMainThread();
            device->impl->context.followMainThread();
        });
}

void releaseSharedGPUDevice()
{
    sharedDeviceHolder().release();
    releaseD3D12Shared();
}

D3D12Context& getD3D12Context(const Device& device)
{
    return *static_cast<D3D12Context*>(device.nativeContext());
}

bool Device::isValid() const
{
    return impl->context.isValid();
}

bool Device::supportsReadback() const
{
    return isValid();
}

std::uint64_t Device::backendGeneration() const
{
    return getD3D12Shared().getGeneration();
}

std::string Device::name() const
{
    if (!isValid())
        return "no D3D12 device";

    return getD3D12Shared().getAdapterName();
}

bool Device::supportsSampleCount(int count) const
{
    if (count <= 1)
        return true;

    if (!isValid())
        return false;

    auto* device = getD3D12Shared().getDevice();

    if (device == nullptr)
        return false;

    const DXGI_FORMAT formats[] = {DXGI_FORMAT_B8G8R8A8_UNORM,
                                   DXGI_FORMAT_R8G8B8A8_UNORM,
                                   DXGI_FORMAT_D32_FLOAT_S8X24_UINT};

    for (auto format: formats)
    {
        D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS levels = {};
        levels.Format = format;
        levels.SampleCount = static_cast<UINT>(count);

        if (FAILED(device->CheckFeatureSupport(
                D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &levels, sizeof(levels)))
            || levels.NumQualityLevels == 0)
            return false;
    }

    return true;
}

bool Device::supportsBlockCompression() const
{
    return isValid();
}

int Device::storageBufferOffsetAlignment() const
{
    return 4;
}

bool Device::supportsIndirectCount() const
{
    return isValid();
}

bool Device::supportsOcclusionQueries() const
{
    return isValid();
}

bool Device::supportsOcclusionSampleCounts() const
{
    return isValid();
}

int Device::maxTextureSlots() const
{
    return isValid() ? GPU::maxTextureSlots : 0;
}

int Device::maxSamplerSlots() const
{
    return isValid() ? samplerTableSlots : 0;
}

bool Device::supportsVertexTextures() const
{
    return isValid();
}

bool Device::stagesShareTextureSlots() const
{
    return true;
}

int Device::maxComputeBufferSlots() const
{
    return isValid() ? maxBufferSlots : 0;
}

int Device::maxTextureLayers() const
{
    return isValid() ? D3D12_REQ_TEXTURE2D_ARRAY_AXIS_DIMENSION : 0;
}

int Device::maxTextureSize3D() const
{
    return isValid() ? D3D12_REQ_TEXTURE3D_U_V_OR_W_DIMENSION : 0;
}

bool Device::supportsCubeArrays() const
{
    return isValid();
}

namespace
{
// Zeroed where the driver cannot be asked.
D3D12_FEATURE_DATA_FORMAT_SUPPORT formatSupport(TextureFormat format)
{
    D3D12_FEATURE_DATA_FORMAT_SUPPORT support = {};
    support.Format = d3d12TextureFormat(format);

    auto* device = getD3D12Shared().getDevice();

    if (device == nullptr
        || FAILED(device->CheckFeatureSupport(
            D3D12_FEATURE_FORMAT_SUPPORT, &support, sizeof(support))))
        return {};

    return support;
}

UINT formatSupport1(TextureFormat format)
{
    return static_cast<UINT>(formatSupport(format).Support1);
}

UINT formatSupport2(TextureFormat format)
{
    return static_cast<UINT>(formatSupport(format).Support2);
}

bool canBeComputeWritten(TextureFormat format)
{
    return isRenderableFormat(format) && !isSrgbFormat(format)
           && format != TextureFormat::BGRA8Unorm;
}
} // namespace

bool Device::supportsComputeWrite(TextureFormat format) const
{
    return isValid() && canBeComputeWritten(format)
           && (formatSupport2(format) & D3D12_FORMAT_SUPPORT2_UAV_TYPED_STORE) != 0;
}

bool Device::supportsComputeReadWrite(TextureFormat format) const
{
    return supportsComputeWrite(format)
           && (formatSupport2(format) & D3D12_FORMAT_SUPPORT2_UAV_TYPED_LOAD) != 0;
}

bool Device::supportsTextureFormat(TextureFormat format) const
{
    return isValid()
           && (formatSupport1(format) & D3D12_FORMAT_SUPPORT1_TEXTURE2D) != 0;
}

bool Device::supportsRenderTarget(TextureFormat format) const
{
    return isValid() && isRenderableFormat(format)
           && (formatSupport1(format) & D3D12_FORMAT_SUPPORT1_RENDER_TARGET) != 0;
}

bool Device::supportsShaderFloat16() const
{
    return isValid();
}

bool Device::supportsSampleRateShading() const
{
    return isValid();
}

bool Device::supportsMipGeneration(TextureFormat format) const
{
    return !isIntegerFormat(format) && supportsComputeReadWrite(format);
}

bool Device::supportsLayeredRendering() const
{
    if (!isValid())
        return false;

    auto* device = getD3D12Shared().getDevice();

    if (device == nullptr)
        return false;

    D3D12_FEATURE_DATA_D3D12_OPTIONS options = {};

    if (FAILED(device->CheckFeatureSupport(
            D3D12_FEATURE_D3D12_OPTIONS, &options, sizeof(options))))
        return false;

    const auto fromVertexShader =
        options
            .VPAndRTArrayIndexFromAnyShaderFeedingRasterizerSupportedWithoutGSEmulation;

    return fromVertexShader == TRUE;
}

int Device::maxThreadgroupMemory() const
{
    constexpr auto cs50GroupsharedBytes = 32 * 1024;
    return isValid() ? cs50GroupsharedBytes : 0;
}

bool Device::supportsRayQueries() const
{
    return isValid() && getD3D12Shared().supportsRayQueries();
}

bool Device::supportsNativeUpscaling() const
{
    return false;
}

bool Device::buildsHardwareRayQueries() const
{
    return Dxc::load().state == Dxc::State::loaded || Precompiled::embedsDxil();
}

bool Device::supportsHalfSimdMatrix() const
{
    return false;
}

bool Device::supportsBFloat16SimdMatrix() const
{
    return false;
}

void* Device::nativeContext() const
{
    return &impl->context;
}

void* Device::nativeDevice() const
{
    return impl->context.getDevice();
}

void* Device::nativeQueue() const
{
    return impl->context.getQueue();
}

void* Device::nativeTextureCache() const
{
    return nullptr;
}

void* Device::nativeSampler(TextureSampling) const
{
    return nullptr;
}

void* Device::createNativeSampler(const SamplerDescriptor& descriptor)
{
    auto& context = impl->context;
    auto slot = context.allocateSamplerDescriptor();

    if (slot.cpu.ptr == 0)
        return nullptr;

    const auto desc = toD3D12SamplerDesc(descriptor);
    context.getDevice()->CreateSampler(&desc, slot.cpu);

    auto data = std::make_unique<D3D12SamplerData>();
    data->slot = slot;

    auto* native = data.get();
    impl->samplers.push_back(std::move(data));
    return native;
}

bool Device::supportsPerBindSamplers() const
{
    return isValid() && hasSamplerTables();
}

bool Device::supportsClampToBorder() const
{
    return isValid();
}

bool Device::supportsMultisampledSampleableDepth() const
{
    return isValid();
}

void Device::trackSubmittedWork(void*) {}

bool Device::hasUnfinishedWork() const
{
    return false;
}

void Device::waitForSubmittedWork()
{
    impl->context.waitFor(impl->context.lastSubmitted());
}
} // namespace eacp::GPU
