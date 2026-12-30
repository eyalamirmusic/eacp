#include "Encoder.h"

#include <ESIMD/ESIMD.h>
#include <eacp/Graphics/Image/Image.h>

#include <cstddef>

namespace eacp::Video
{

void compositeOverBlackBGRA(const Graphics::Image& image,
                            std::uint8_t* dst,
                            int width,
                            int height,
                            int dstStride)
{
    esimd::compositeOverBlackToBgra(
        image.pixels().data(), image.width() * 4, dst, dstStride, width, height);
}

void premultiplyToBGRA(const Graphics::Image& image,
                       std::uint8_t* dst,
                       int width,
                       int height,
                       int dstStride)
{
    compositeOverBlackBGRA(image, dst, width, height, dstStride);

    for (auto y = 0; y < height; ++y)
    {
        auto* target = dst + (std::ptrdiff_t) y * dstStride;
        const auto* source =
            image.pixels().data() + (std::ptrdiff_t) y * image.width() * 4;

        for (auto x = 0; x < width; ++x)
            target[x * 4 + 3] = source[x * 4 + 3];
    }
}

void Encoder::waitUntilReady(Time::MS) {}

bool Encoder::canCaptureNativeContent(Graphics::View&, float, int, int)
{
    return false;
}

CaptureResult Encoder::captureNativeContent(Graphics::View&, float, double)
{
    return CaptureResult::Unavailable;
}

bool Encoder::appendNativeContent(Graphics::View& view, float scale, double pts)
{
    return captureNativeContent(view, scale, pts) == CaptureResult::Accepted;
}

int Encoder::lostFrames() const
{
    return 0;
}

} // namespace eacp::Video
