#pragma once

#include <eacp/GPU/GPU.h>
#include <eacp/Graphics/Image/ImageOps.h>

// What SharedTextureHarness draws and SharedTextureTests reads back.
namespace SharedTexturePattern
{
constexpr auto width = 37;
constexpr auto height = 21;
constexpr auto count = 2;
constexpr auto generation = std::uint64_t {0x123456789abcdef0};

constexpr auto harnessSucceeded = 0;
constexpr auto harnessNotConnected = 3;
constexpr auto harnessFailed = 4;

inline eacp::Graphics::Color background(int index)
{
    return index == 0 ? eacp::Graphics::Color {1.f, 0.f, 0.f}
                      : eacp::Graphics::Color {0.f, 0.f, 1.f};
}

inline eacp::Graphics::Color corner(int index)
{
    return index == 0 ? eacp::Graphics::Color {0.f, 1.f, 0.f}
                      : eacp::Graphics::Color {1.f, 1.f, 0.f};
}

inline eacp::Graphics::Rect cornerArea(int index)
{
    return {0.f, 0.f, 10.f + (float) index, 5.f + (float) index};
}

inline bool holds(const eacp::GPU::Texture& texture, int index)
{
    if (!texture.isValid() || texture.width() != width || texture.height() != height)
        return false;

    auto bgra = eacp::Vector<std::uint8_t> {};
    bgra.resize((std::size_t) (width * height * 4));
    texture.read(bgra.data());

    const auto area = cornerArea(index);

    for (auto y = 0; y < height; ++y)
    {
        for (auto x = 0; x < width; ++x)
        {
            const auto inCorner = x < (int) area.w && y < (int) area.h;
            const auto color = inCorner ? corner(index) : background(index);
            const auto* texel = bgra.data() + (y * width + x) * 4;
            const auto actual = eacp::Graphics::packRgba8(
                (int) texel[2], (int) texel[1], (int) texel[0], (int) texel[3]);

            if (actual != eacp::Graphics::packRgba8(color))
                return false;
        }
    }

    return true;
}
} // namespace SharedTexturePattern
