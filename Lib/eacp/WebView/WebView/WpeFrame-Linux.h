#pragma once

#include <eacp/Graphics/Image/Image.h>

#include <cstdint>
#include <vector>

namespace eacp::Graphics::detail
{
// Holds premultiplied BGRA; toImage converts to straight RGBA.
class WpeFrame
{
public:
    void store(const std::uint8_t* bgra, int width, int height, int stride);

    bool isEmpty() const;
    int width() const;
    int height() const;

    // Tightly packed rows, width * 4 bytes each.
    const std::uint8_t* data() const;

    Image toImage() const;

private:
    std::vector<std::uint8_t> pixels;
    int frameWidth = 0;
    int frameHeight = 0;
};
} // namespace eacp::Graphics::detail
