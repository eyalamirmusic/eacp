#include "Encoder.h"

#include <ESIMD/ESIMD.h>
#include <eacp/Graphics/Image/Image.h>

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

void Encoder::waitUntilReady(Time::MS) {}

bool Encoder::canCaptureNativeContent(Graphics::View&, float, int, int)
{
    return false;
}

bool Encoder::appendNativeContent(Graphics::View&, float, double)
{
    return false;
}

} // namespace eacp::Video
