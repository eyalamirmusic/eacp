#include "V4l2Frames-Linux.h"

#include <ESIMD/ESIMD.h>

#include <algorithm>
#include <cstring>

namespace eacp::Cameras::V4l2
{
namespace
{
// Byte offsets of the channels in a packed pixel.
struct RgbLayout
{
    int bytes = 0;
    int red = 0;
    int green = 0;
    int blue = 0;
};

struct YuyvLayout
{
    int luma = 0;
    int cb = 0;
    int cr = 0;
};

std::optional<RgbLayout> rgbLayoutOf(std::uint32_t fourcc)
{
    switch (fourcc)
    {
        case V4L2_PIX_FMT_BGR24:
            return RgbLayout {3, 2, 1, 0};
        case V4L2_PIX_FMT_RGB24:
            return RgbLayout {3, 0, 1, 2};
        case V4L2_PIX_FMT_XBGR32:
        case V4L2_PIX_FMT_ABGR32:
        case V4L2_PIX_FMT_BGR32:
            return RgbLayout {4, 2, 1, 0};
        case V4L2_PIX_FMT_RGBX32:
        case V4L2_PIX_FMT_RGBA32:
            return RgbLayout {4, 0, 1, 2};
        default:
            return std::nullopt;
    }
}

std::optional<YuyvLayout> yuyvLayoutOf(std::uint32_t fourcc)
{
    switch (fourcc)
    {
        case V4L2_PIX_FMT_YUYV:
            return YuyvLayout {0, 1, 3};
        case V4L2_PIX_FMT_UYVY:
            return YuyvLayout {1, 0, 2};
        default:
            return std::nullopt;
    }
}

bool isJpeg(std::uint32_t fourcc)
{
    return fourcc == V4L2_PIX_FMT_MJPEG || fourcc == V4L2_PIX_FMT_JPEG;
}

int smallestBytesPerRow(std::uint32_t fourcc, int width)
{
    if (auto layout = rgbLayoutOf(fourcc))
        return width * layout->bytes;

    if (yuyvLayoutOf(fourcc))
        return (width + 1) / 2 * 4;

    return fourcc == V4L2_PIX_FMT_NV12 ? (width + 1) / 2 * 2 : 0;
}

bool holdsRows(const RawFrame& raw, int rows)
{
    auto needed = (std::int64_t) raw.bytesPerRow * (rows - 1)
                  + smallestBytesPerRow(raw.fourcc, raw.width);

    return (std::int64_t) raw.data.size() >= needed;
}

int nv12Bytes(int width, int height)
{
    return width * (height + height / 2);
}

void copyNv12(const RawFrame& raw, int width, int height, std::uint8_t* out)
{
    auto stride = (std::ptrdiff_t) raw.bytesPerRow;
    const auto* chroma = raw.data.data() + stride * raw.height;

    for (auto y = 0; y < height; ++y)
        std::memcpy(out + (std::ptrdiff_t) y * width,
                    raw.data.data() + y * stride,
                    (std::size_t) width);

    for (auto y = 0; y < height / 2; ++y)
        std::memcpy(out + (std::ptrdiff_t) (height + y) * width,
                    chroma + y * stride,
                    (std::size_t) width);
}

std::uint8_t average(int a, int b)
{
    return (std::uint8_t) ((a + b + 1) / 2);
}

void copyYuyv(
    const RawFrame& raw, YuyvLayout layout, int width, int height, std::uint8_t* out)
{
    auto stride = (std::ptrdiff_t) raw.bytesPerRow;

    for (auto y = 0; y < height; ++y)
    {
        const auto* row = raw.data.data() + y * stride + layout.luma;
        auto* luma = out + (std::ptrdiff_t) y * width;

        for (auto x = 0; x < width; ++x)
            luma[x] = row[x * 2];
    }

    for (auto y = 0; y < height / 2; ++y)
    {
        const auto* upper = raw.data.data() + y * 2 * stride;
        const auto* lower = upper + stride;
        auto* chroma = out + (std::ptrdiff_t) (height + y) * width;

        for (auto x = 0; x < width / 2; ++x)
        {
            chroma[x * 2] =
                average(upper[x * 4 + layout.cb], lower[x * 4 + layout.cb]);
            chroma[x * 2 + 1] =
                average(upper[x * 4 + layout.cr], lower[x * 4 + layout.cr]);
        }
    }
}

void copyRgbToBgra(const RawFrame& raw, RgbLayout layout, std::uint8_t* out)
{
    for (auto y = 0; y < raw.height; ++y)
    {
        const auto* row = raw.data.data() + (std::ptrdiff_t) y * raw.bytesPerRow;

        for (auto x = 0; x < raw.width; ++x, row += layout.bytes, out += 4)
        {
            out[0] = row[layout.blue];
            out[1] = row[layout.green];
            out[2] = row[layout.red];
            out[3] = 255;
        }
    }
}

// 16.16 fixed point, BT.601 full range.
constexpr auto fixedOne = 65536;
constexpr auto fixedHalf = fixedOne / 2;
constexpr auto chromaZero = 128 * fixedOne;

std::uint8_t toByte(int fixed)
{
    return (std::uint8_t) std::clamp((fixed + fixedHalf) / fixedOne, 0, 255);
}

void copyRgbToNv12(
    const RawFrame& raw, RgbLayout layout, int width, int height, std::uint8_t* out)
{
    auto stride = (std::ptrdiff_t) raw.bytesPerRow;

    for (auto y = 0; y < height; ++y)
    {
        const auto* row = raw.data.data() + y * stride;
        auto* luma = out + (std::ptrdiff_t) y * width;

        for (auto x = 0; x < width; ++x, row += layout.bytes)
            luma[x] = toByte(19595 * row[layout.red] + 38470 * row[layout.green]
                             + 7471 * row[layout.blue]);
    }

    for (auto y = 0; y < height / 2; ++y)
    {
        const auto* upper = raw.data.data() + y * 2 * stride;
        const auto* lower = upper + stride;
        auto* chroma = out + (std::ptrdiff_t) (height + y) * width;

        for (auto x = 0; x < width; x += 2)
        {
            auto left = x * layout.bytes;
            auto right = left + layout.bytes;
            auto mean = [&](int channel)
            {
                return (upper[left + channel] + upper[right + channel]
                        + lower[left + channel] + lower[right + channel] + 2)
                       / 4;
            };

            auto red = mean(layout.red);
            auto green = mean(layout.green);
            auto blue = mean(layout.blue);

            chroma[x] =
                toByte(chromaZero - 11059 * red - 21709 * green + fixedHalf * blue);
            chroma[x + 1] =
                toByte(chromaZero + fixedHalf * red - 27439 * green - 5329 * blue);
        }
    }
}
} // namespace

bool isDeliverable(std::uint32_t fourcc)
{
    return fourcc == V4L2_PIX_FMT_NV12 || isJpeg(fourcc)
           || rgbLayoutOf(fourcc).has_value() || yuyvLayoutOf(fourcc).has_value();
}

YuvEncoding encodingOf(const v4l2_pix_format& format)
{
    auto usesDefaultMatrix = format.ycbcr_enc == V4L2_YCBCR_ENC_DEFAULT;
    auto usesDefaultRange = format.quantization == V4L2_QUANTIZATION_DEFAULT;

    auto matrix = usesDefaultMatrix
                      ? (std::uint32_t) V4L2_MAP_YCBCR_ENC_DEFAULT(format.colorspace)
                      : format.ycbcr_enc;

    if (isJpeg(format.pixelformat) && usesDefaultMatrix)
        matrix = V4L2_YCBCR_ENC_601;

    auto isBt601 = matrix == V4L2_YCBCR_ENC_601 || matrix == V4L2_YCBCR_ENC_XV601;

    auto isFullRange =
        usesDefaultRange
            ? isJpeg(format.pixelformat) || format.colorspace == V4L2_COLORSPACE_JPEG
            : format.quantization == V4L2_QUANTIZATION_FULL_RANGE;

    return {isBt601 ? YuvMatrix::BT601 : YuvMatrix::BT709, isFullRange};
}

bool describeRawFrame(const v4l2_pix_format& format, RawFrame& frame)
{
    auto limit = (std::uint32_t) maxFrameDimension;

    if (!isDeliverable(format.pixelformat) || format.width < 2 || format.height < 2
        || format.width > limit || format.height > limit
        || format.bytesperline > limit * 8)
        return false;

    frame.fourcc = format.pixelformat;
    frame.width = (int) format.width;
    frame.height = (int) format.height;
    frame.bytesPerRow = std::max((int) format.bytesperline,
                                 smallestBytesPerRow(frame.fourcc, frame.width));
    frame.encoding = encodingOf(format);
    return true;
}

bool FrameConverter::convert(const RawFrame& raw,
                             PixelFormat wanted,
                             PackedFrame& out)
{
    if (raw.width < 2 || raw.height < 2 || raw.width > maxFrameDimension
        || raw.height > maxFrameDimension
        || raw.bytesPerRow < smallestBytesPerRow(raw.fourcc, raw.width))
        return false;

    out.format = wanted;
    return rgbLayoutOf(raw.fourcc).has_value() ? convertRgb(raw, wanted, out)
                                               : convertYuv(raw, wanted, out);
}

bool FrameConverter::convertRgb(const RawFrame& raw,
                                PixelFormat wanted,
                                PackedFrame& out)
{
    if (!holdsRows(raw, raw.height))
        return false;

    auto layout = *rgbLayoutOf(raw.fourcc);
    out.encoding = {};

    if (wanted == PixelFormat::BGRA8)
    {
        out.width = raw.width;
        out.height = raw.height;
        out.pixels.resize(out.width * out.height * 4);
        copyRgbToBgra(raw, layout, out.pixels.data());
        return true;
    }

    out.width = raw.width & ~1;
    out.height = raw.height & ~1;
    out.pixels.resize(nv12Bytes(out.width, out.height));
    copyRgbToNv12(raw, layout, out.width, out.height, out.pixels.data());
    return true;
}

bool FrameConverter::convertYuv(const RawFrame& raw,
                                PixelFormat wanted,
                                PackedFrame& out)
{
    auto width = raw.width & ~1;
    auto height = raw.height & ~1;
    auto& nv12 = wanted == PixelFormat::NV12 ? out.pixels : scratch;

    nv12.resize(nv12Bytes(width, height));

    if (isJpeg(raw.fourcc))
    {
        if (!jpeg.decodeToNv12(raw.data, raw.width, raw.height, nv12.data()))
            return false;
    }
    else if (auto layout = yuyvLayoutOf(raw.fourcc))
    {
        if (!holdsRows(raw, raw.height))
            return false;

        copyYuyv(raw, *layout, width, height, nv12.data());
    }
    else
    {
        if (raw.fourcc != V4L2_PIX_FMT_NV12
            || !holdsRows(raw, raw.height + height / 2))
            return false;

        copyNv12(raw, width, height, nv12.data());
    }

    out.width = width;
    out.height = height;
    out.encoding = raw.encoding;

    if (wanted == PixelFormat::NV12)
        return true;

    CameraFrame(width,
                height,
                PixelFormat::NV12,
                width,
                0.0,
                nv12.data(),
                nullptr,
                0,
                raw.encoding.matrix,
                raw.encoding.fullRange)
        .toImage(rgba);

    if (!rgba.isValid())
        return false;

    out.pixels.resize(width * height * 4);
    esimd::swapRedBlue(rgba.pixels().data(), out.pixels.data(), width * height);
    return true;
}
} // namespace eacp::Cameras::V4l2
