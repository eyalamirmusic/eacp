#include "FrameImage.h"

#include <ESIMD/ESIMD.h>

namespace eacp::Video
{
namespace
{
esimd::YuvToRgb inByteUnits(const YuvTransform& transform)
{
    auto result = esimd::YuvToRgb {};
    result.lumaOffset = transform.lumaOffset * 255.0f;
    result.lumaScale = transform.lumaScale;
    result.chromaOffset = transform.chromaOffset * 255.0f;
    result.chromaScale = transform.chromaScale;
    result.redV = transform.redV;
    result.greenU = transform.greenU;
    result.greenV = transform.greenV;
    result.blueU = transform.blueU;
    return result;
}

Graphics::Image nv12ToImage(const VideoFrame& frame)
{
    auto width = frame.width();
    auto height = frame.height();

    if (width < 2 || height < 2)
        return {};

    auto image = Graphics::Image {};
    auto* rgba = image.prepareForOverwrite(width, height);

    if (rgba == nullptr)
        return {};

    auto stride = frame.bytesPerRow();
    esimd::convertNv12ToRgba(frame.pixels(),
                             stride,
                             frame.chromaPlane(),
                             stride,
                             inByteUnits(frame.yuvTransform()),
                             rgba,
                             width,
                             height);
    return image;
}

Graphics::Image bgraToImage(const VideoFrame& frame)
{
    auto stride = frame.bytesPerRow() != 0 ? frame.bytesPerRow() : frame.width() * 4;
    return imageFromBgra(frame.pixels(), frame.width(), frame.height(), stride);
}
} // namespace

Graphics::Image
    imageFromBgra(const std::uint8_t* bgra, int width, int height, int bytesPerRow)
{
    if (bgra == nullptr)
        return {};

    auto image = Graphics::Image {};
    auto* rgba = image.prepareForOverwrite(width, height);

    if (rgba != nullptr)
        esimd::convertBgraToRgba(bgra, bytesPerRow, rgba, width, height);

    return image;
}

Graphics::Image toImage(const VideoFrame& frame)
{
    if (!frame.isValid() || frame.width() <= 0 || frame.height() <= 0)
        return {};

    if (frame.pixels() != nullptr)
        return frame.format() == FramePixelFormat::NV12 ? nv12ToImage(frame)
                                                        : bgraToImage(frame);

    return nativeBufferToImage(frame.nativeBuffer());
}
} // namespace eacp::Video
