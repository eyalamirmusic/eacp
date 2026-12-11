#pragma once

#include "../Pixels.h"

#include <eacp/GPU/GPU.h>

// Whether every texel of an RGBA8 or BGRA8 texture is `color`, all four
// channels within one 8-bit step.
inline bool textureHolds(const eacp::GPU::Texture& texture,
                         const eacp::Graphics::Color& color)
{
    if (!texture.isValid())
        return false;

    auto bytes = eacp::Vector<std::uint8_t> {};
    bytes.resize((std::size_t) (texture.width() * texture.height() * 4));
    texture.read(bytes.data());

    auto texel = eacp::Graphics::packRgba8(color);

    if (texture.format() == eacp::GPU::TextureFormat::BGRA8Unorm)
        texel = eacp::Graphics::packRgba8(
            eacp::Graphics::Color {color.b, color.g, color.r, color.a});

    for (auto index = std::size_t {0}; index < bytes.size(); index += 4)
    {
        auto read = (std::uint32_t) bytes[index]
                    | (std::uint32_t) bytes[index + 1] << 8
                    | (std::uint32_t) bytes[index + 2] << 16
                    | (std::uint32_t) bytes[index + 3] << 24;

        if (!texelsNear(read, texel, 1))
            return false;
    }

    return true;
}

// One opaque RGBA8 texel of the colour given, so a draw sampling it is about
// where the quad lands and never about how the texture is sampled.
inline eacp::GPU::Texture
    solidTexture(std::uint8_t r, std::uint8_t g, std::uint8_t b)
{
    const std::uint8_t pixel[] = {r, g, b, 255};

    auto descriptor = eacp::GPU::TextureDescriptor {};
    descriptor.width = 1;
    descriptor.height = 1;

    return eacp::GPU::Device::shared().makeTexture(descriptor, pixel);
}

// Whether a read-back image is `color` at (1, 1), within what 8 bits allow.
inline bool imageHolds(const eacp::Graphics::Image& image,
                       const eacp::Graphics::Color& color)
{
    return image.isValid() && isNearColor(image.at(1, 1), color, 0.01f);
}
