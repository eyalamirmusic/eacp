#pragma once

#include "Pixels.h"

#include <eacp/GPU/GPU.h>

#include <cstdint>
#include <functional>
#include <utility>

namespace eacp::Testing
{
using FrameDraw = std::function<void(GPU::Frame&)>;

// A view whose one frame, rendered off-screen, runs `draw`. Unless the frame
// is bare, the drawable gets a black pass of its own after it, since a frame
// with nothing to present has nothing for the snapshot to hand back.
struct FrameRunner final : GPU::GPUView
{
    explicit FrameRunner(int samples = 1, bool bare = false)
        : bare(bare)
    {
        setSampleCount(samples);
    }

    void render(GPU::Frame& frame) override
    {
        draw(frame);

        if (!bare)
            frame.beginPass({Graphics::Color::black()});
    }

    FrameDraw draw = [](GPU::Frame&) {};
    bool bare;
};

// One off-screen frame of a size-by-size view running `draw`, read back.
inline Graphics::Image
    runFrame(FrameDraw draw, float size = 4.f, int samples = 1, bool bare = false)
{
    auto view = FrameRunner {samples, bare};
    view.draw = std::move(draw);
    view.setBounds({0.f, 0.f, size, size});
    return view.renderToImage(1.f);
}

// A frame without the closing pass: `draw` fills the drawable itself, or
// leaves it alone.
inline Graphics::Image
    runBareFrame(FrameDraw draw, float size = 4.f, int samples = 1)
{
    return runFrame(std::move(draw), size, samples, true);
}

// One image of an RGBA8 texture at `level`: `slice` is the array layer, the
// cube face or, in a volume, the z.
inline Vector<std::uint32_t>
    readLevel(const GPU::Texture& texture, int level, int slice = 0)
{
    const auto volume = texture.kind() == GPU::TextureType::ThreeD;
    auto region = GPU::TextureRegion::wholeLevel(level, volume ? 0 : slice);

    if (volume)
    {
        region.origin.z = slice;
        region.size.depth = 1;
    }

    auto values = Vector<std::uint32_t> {};
    values.resize((std::size_t) (GPU::mipExtent(texture.width(), level)
                                 * GPU::mipExtent(texture.height(), level)));
    texture.readSubresource(region, values.data());
    return values;
}

// Whether every texel of an RGBA8 or BGRA8 texture is `color`, all four
// channels within one 8-bit step.
inline bool textureHolds(const GPU::Texture& texture, const Graphics::Color& color)
{
    if (!texture.isValid())
        return false;

    auto bytes = Vector<std::uint8_t> {};
    bytes.resize((std::size_t) (texture.width() * texture.height() * 4));
    texture.read(bytes.data());

    auto texel = Graphics::packRgba8(color);

    if (texture.format() == GPU::TextureFormat::BGRA8Unorm)
        texel = Graphics::packRgba8(
            Graphics::Color {color.b, color.g, color.r, color.a});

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
inline GPU::Texture solidTexture(std::uint8_t r, std::uint8_t g, std::uint8_t b)
{
    const std::uint8_t pixel[] = {r, g, b, 255};

    auto descriptor = GPU::TextureDescriptor {.width = 1, .height = 1};

    return GPU::Device::shared().makeTexture(descriptor, pixel);
}
} // namespace eacp::Testing
