#include "Camera.h"

#include <eacp/Graphics/Image/Image.h>
#include <ESIMD/ESIMD.h>

namespace eacp::Cameras
{
namespace
{
// `out` is left empty on a bad size.
void bgraToImage(const std::uint8_t* data,
                 int width,
                 int height,
                 int bytesPerRow,
                 Graphics::Image& out)
{
    auto* dst = out.prepareForOverwrite(width, height);
    if (dst == nullptr)
        return;

    esimd::convertBgraToRgba(data, bytesPerRow, dst, width, height);
}

esimd::YuvToRgb coefficientsFor(YuvMatrix matrix, bool fullRange)
{
    auto kr = matrix == YuvMatrix::BT709 ? 0.2126f : 0.299f;
    auto kb = matrix == YuvMatrix::BT709 ? 0.0722f : 0.114f;
    auto kg = 1.0f - kr - kb;

    auto result = esimd::YuvToRgb {};
    result.lumaOffset = fullRange ? 0.0f : 16.0f;
    result.lumaScale = fullRange ? 1.0f : 255.0f / 219.0f;
    result.chromaScale = fullRange ? 1.0f : 255.0f / 224.0f;
    result.redV = 2.0f * (1.0f - kr);
    result.greenU = 2.0f * kb * (1.0f - kb) / kg;
    result.greenV = 2.0f * kr * (1.0f - kr) / kg;
    result.blueU = 2.0f * (1.0f - kb);
    return result;
}

void nv12ToImage(const CameraFrame& frame, Graphics::Image& out)
{
    auto width = frame.width();
    auto height = frame.height();

    if (width < 2 || height < 2)
    {
        out = {};
        return;
    }

    auto* dst = out.prepareForOverwrite(width, height);

    if (dst == nullptr)
        return;

    auto stride = frame.bytesPerRow();
    esimd::convertNv12ToRgba(
        frame.data(),
        stride,
        frame.chromaPlane(),
        stride,
        coefficientsFor(frame.yuvMatrix(), frame.fullRangeYuv()),
        dst,
        width,
        height);
}
} // namespace

CameraFrame::CameraFrame(int width,
                         int height,
                         PixelFormat format,
                         int bytesPerRow,
                         double timestampSeconds,
                         const std::uint8_t* data,
                         void* nativeBuffer,
                         int rotationDegrees,
                         YuvMatrix yuvMatrix,
                         bool fullRangeYuv)
    : frameWidth(width)
    , frameHeight(height)
    , pixelFormat(format)
    , rowBytes(bytesPerRow)
    , timestamp(timestampSeconds)
    , pixels(data)
    , buffer(nativeBuffer)
    , rotation(rotationDegrees)
    , matrix(yuvMatrix)
    , fullRange(fullRangeYuv)
{
}

const std::uint8_t* CameraFrame::chromaPlane() const
{
    if (pixels == nullptr || pixelFormat != PixelFormat::NV12)
        return nullptr;

    return pixels + (std::size_t) rowBytes * (std::size_t) frameHeight;
}

Graphics::Image CameraFrame::toImage() const
{
    auto image = Graphics::Image {};
    toImage(image);
    return image;
}

void CameraFrame::toImage(Graphics::Image& reuse) const
{
    if (pixels == nullptr || frameWidth <= 0 || frameHeight <= 0)
    {
        reuse = {};
        return;
    }

    if (pixelFormat == PixelFormat::NV12)
        nv12ToImage(*this, reuse);
    else
        bgraToImage(pixels, frameWidth, frameHeight, rowBytes, reuse);
}
} // namespace eacp::Cameras
