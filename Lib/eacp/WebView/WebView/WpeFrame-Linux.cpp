#include "WpeFrame-Linux.h"

#include <eacp/Graphics/Image/ImageOps.h>

#include <cstring>

namespace eacp::Graphics::detail
{
void WpeFrame::store(const std::uint8_t* bgra, int width, int height, int stride)
{
    if (bgra == nullptr || width <= 0 || height <= 0 || stride < width * 4)
        return;

    auto rowBytes = (std::size_t) width * 4;
    pixels.resize(rowBytes * (std::size_t) height);

    for (auto y = 0; y < height; ++y)
        std::memcpy(pixels.data() + rowBytes * (std::size_t) y,
                    bgra + (std::size_t) stride * (std::size_t) y,
                    rowBytes);

    frameWidth = width;
    frameHeight = height;
}

bool WpeFrame::isEmpty() const
{
    return pixels.empty();
}

int WpeFrame::width() const
{
    return frameWidth;
}

int WpeFrame::height() const
{
    return frameHeight;
}

const std::uint8_t* WpeFrame::data() const
{
    return pixels.data();
}

Image WpeFrame::toImage() const
{
    if (isEmpty())
        return {};

    return imageFromPremultipliedBgra(
        pixels.data(), frameWidth, frameHeight, (std::size_t) frameWidth * 4);
}
} // namespace eacp::Graphics::detail
