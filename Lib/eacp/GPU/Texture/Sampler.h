#pragma once

#include "Texture.h"

#include <cstddef>
#include <limits>
#include <optional>

namespace eacp::GPU
{
enum class CompareFunction;

enum class SamplerAddressMode
{
    ClampToEdge,
    Repeat,
    MirrorRepeat,
    ClampToBorder
};

enum class SamplerFilter
{
    Nearest,
    Linear
};

// None reads level 0 whatever other levels exist.
enum class SamplerMipFilter
{
    None,
    Nearest,
    Linear
};

enum class SamplerBorderColor
{
    TransparentBlack,
    OpaqueBlack,
    OpaqueWhite
};

struct SamplerDescriptor
{
    SamplerAddressMode addressU = SamplerAddressMode::ClampToEdge;
    SamplerAddressMode addressV = SamplerAddressMode::ClampToEdge;
    SamplerAddressMode addressW = SamplerAddressMode::ClampToEdge;

    SamplerFilter minFilter = SamplerFilter::Nearest;
    SamplerFilter magFilter = SamplerFilter::Nearest;
    SamplerMipFilter mipFilter = SamplerMipFilter::None;

    // Applies only when isFullyLinear(); clamped to the device's limit.
    int maxAnisotropy = 1;

    // Depth comparison: samples 1 where `reference compare texel` holds, else 0.
    std::optional<CompareFunction> compare;

    SamplerBorderColor borderColor = SamplerBorderColor::TransparentBlack;

    float lodMinClamp = 0.f;
    float lodMaxClamp = std::numeric_limits<float>::max();

    bool operator==(const SamplerDescriptor&) const = default;

    // One filter for min, mag and mip, one address mode on every axis, and
    // LessEqual where it compares.
    static SamplerDescriptor from(const TextureSampling& sampling);

    bool isFullyLinear() const;
};

std::size_t hashOf(const SamplerDescriptor& descriptor);

struct SamplerDescriptorHash
{
    std::size_t operator()(const SamplerDescriptor& descriptor) const;
};

// Valid while the Device that made it lives; bind it only on that Device's passes.
class Sampler
{
public:
    Sampler() = default;

    bool isValid() const;

    const SamplerDescriptor& descriptor() const;

    // id<MTLSamplerState> on Metal, VkSampler on Vulkan, a backend record on D3D12.
    void* nativeSampler() const;

    bool operator==(const Sampler& other) const;

private:
    friend class Device;

    Sampler(void* nativeHandle, const SamplerDescriptor& samplerDescriptor);

    void* native = nullptr;
    SamplerDescriptor description;
};
} // namespace eacp::GPU

template <>
struct std::hash<eacp::GPU::SamplerDescriptor> : eacp::GPU::SamplerDescriptorHash
{
};
