#include "LinuxCommon.h"

#include <eacp/TestSupport/Nv12.h>

using namespace nano;
using namespace eacp;

namespace CameraTests::V4l2FramesTests
{
using Cameras::PixelFormat;
using Cameras::YuvMatrix;

constexpr auto width = 38;
constexpr auto height = 6;

V4l2::YuvEncoding encodingFor(const Testing::Nv12Color& color)
{
    return {color.bt709 ? YuvMatrix::BT709 : YuvMatrix::BT601, color.fullRange};
}

bool convertsTo(const V4l2::RawFrame& raw,
                int evenHeight,
                const Testing::Rgb8& color)
{
    auto converter = V4l2::FrameConverter {};
    auto frame = V4l2::PackedFrame {};
    auto evenWidth = raw.width & ~1;

    return converter.convert(raw, PixelFormat::BGRA8, frame)
           && frame.width == evenWidth && frame.height == evenHeight
           && isSolidBgra(
               frame.pixels, evenWidth, evenHeight, {color.r, color.g, color.b}, 1);
}

bool keepsSamples(const V4l2::RawFrame& raw, const Testing::Nv12Sample& sample)
{
    auto converter = V4l2::FrameConverter {};
    auto frame = V4l2::PackedFrame {};

    return converter.convert(raw, PixelFormat::NV12, frame)
           && frame.encoding == raw.encoding
           && isSolidNv12(frame.pixels,
                          raw.width & ~1,
                          raw.height & ~1,
                          sample.luma,
                          sample.cb,
                          sample.cr,
                          0);
}

struct PackedYuv
{
    std::uint32_t fourcc = 0;
    int bytesPerRow = 0;
    Bytes pixels;
};

PackedYuv yuyv(int frameWidth, int frameHeight, int padding, Testing::Nv12Sample s)
{
    auto bytesPerRow = (frameWidth + 1) / 2 * 4 + padding;
    return {V4L2_PIX_FMT_YUYV,
            bytesPerRow,
            solidPairs(
                frameWidth, frameHeight, bytesPerRow, {s.luma, s.cb, s.luma, s.cr})};
}

PackedYuv uyvy(int frameWidth, int frameHeight, int padding, Testing::Nv12Sample s)
{
    auto bytesPerRow = (frameWidth + 1) / 2 * 4 + padding;
    return {V4L2_PIX_FMT_UYVY,
            bytesPerRow,
            solidPairs(
                frameWidth, frameHeight, bytesPerRow, {s.cb, s.luma, s.cr, s.luma})};
}

auto tPackedYuvColors = test("V4l2Frames/packedYuvKnownColors") = []
{
    for (const auto& color: Testing::knownNv12Colors)
    {
        for (auto padding: {0, 26})
        {
            for (const auto& source: {yuyv(width, height, padding, color.sample),
                                      uyvy(width, height, padding, color.sample)})
            {
                auto raw = V4l2::RawFrame {source.pixels,
                                           source.fourcc,
                                           width,
                                           height,
                                           source.bytesPerRow,
                                           encodingFor(color)};

                check(convertsTo(raw, height, color.expected));
                check(keepsSamples(raw, color.sample));
            }
        }
    }
};

auto tNv12Colors = test("V4l2Frames/nv12KnownColors") = []
{
    for (const auto& color: Testing::knownNv12Colors)
    {
        for (auto bytesPerRow: {width, width + 26})
        {
            auto pixels =
                Testing::solidNv12(width, height, bytesPerRow, color.sample);
            auto raw = V4l2::RawFrame {pixels,
                                       V4L2_PIX_FMT_NV12,
                                       width,
                                       height,
                                       bytesPerRow,
                                       encodingFor(color)};

            check(convertsTo(raw, height, color.expected));
            check(keepsSamples(raw, color.sample));
        }
    }
};

auto tOddYuvSizes = test("V4l2Frames/yuvDropsAnOddLastRowAndColumn") = []
{
    auto sample = Testing::Nv12Sample {76, 85, 255};

    for (const auto& source: {yuyv(37, 5, 6, sample), uyvy(37, 5, 0, sample)})
    {
        auto raw = V4l2::RawFrame {
            source.pixels, source.fourcc, 37, 5, source.bytesPerRow, {}};

        check(convertsTo(raw, 4, {254, 0, 0}));
        check(keepsSamples(raw, sample));
    }
};

auto tRowsStayInPlace = test("V4l2Frames/chromaAveragesTwoRows") = []
{
    auto pixels = Bytes {10, 100, 20, 200, 30, 110, 40, 210};
    auto raw = V4l2::RawFrame {pixels, V4L2_PIX_FMT_YUYV, 2, 2, 4, {}};
    auto converter = V4l2::FrameConverter {};
    auto frame = V4l2::PackedFrame {};

    check(converter.convert(raw, PixelFormat::NV12, frame));
    check(frame.pixels == Bytes {10, 20, 30, 40, 105, 205});
};

struct RgbCase
{
    std::uint32_t fourcc = 0;
    int bytes = 0;
    int red = 0;
    int blue = 0;
};

constexpr RgbCase rgbCases[] = {{V4L2_PIX_FMT_BGR24, 3, 2, 0},
                                {V4L2_PIX_FMT_RGB24, 3, 0, 2},
                                {V4L2_PIX_FMT_XBGR32, 4, 2, 0},
                                {V4L2_PIX_FMT_ABGR32, 4, 2, 0},
                                {V4L2_PIX_FMT_BGR32, 4, 2, 0},
                                {V4L2_PIX_FMT_RGBX32, 4, 0, 2},
                                {V4L2_PIX_FMT_RGBA32, 4, 0, 2}};

auto tRgb = test("V4l2Frames/rgbLayoutsPaddingAndOddSizes") = []
{
    constexpr auto padding = 5;

    for (const auto& layout: rgbCases)
    {
        auto bytesPerRow = 37 * layout.bytes + padding;
        auto pixels = Bytes {};
        pixels.resize(bytesPerRow * 5, rowPaddingByte);

        for (auto y = 0; y < 5; ++y)
        {
            for (auto x = 0; x < 37; ++x)
            {
                auto* pixel = pixels.data() + y * bytesPerRow + x * layout.bytes;
                pixel[layout.red] = 254;
                pixel[1] = 0;
                pixel[layout.blue] = 0;
            }
        }

        auto raw = V4l2::RawFrame {pixels, layout.fourcc, 37, 5, bytesPerRow, {}};
        auto converter = V4l2::FrameConverter {};
        auto frame = V4l2::PackedFrame {};

        check(converter.convert(raw, PixelFormat::BGRA8, frame));
        check(isSolidBgra(frame.pixels, 37, 5, {254, 0, 0}, 0));

        check(converter.convert(raw, PixelFormat::NV12, frame));
        check(isSolidNv12(frame.pixels, 36, 4, 76, 85, 255, 1));
        check(frame.encoding == V4l2::YuvEncoding {YuvMatrix::BT601, true});
    }
};

auto tShortFrames = test("V4l2Frames/rejectsShortFrames") = []
{
    auto converter = V4l2::FrameConverter {};
    auto frame = V4l2::PackedFrame {};
    auto source = yuyv(width, height, 0, {});
    auto nv12 = Testing::solidNv12(width, height, width, {});

    for (auto missing: {1, source.bytesPerRow, source.pixels.size()})
    {
        auto raw =
            V4l2::RawFrame {{source.pixels.data(), source.pixels.size() - missing},
                            source.fourcc,
                            width,
                            height,
                            source.bytesPerRow,
                            {}};
        check(!converter.convert(raw, PixelFormat::BGRA8, frame));
    }

    for (auto missing: {1, width * height / 2, nv12.size()})
    {
        auto raw = V4l2::RawFrame {{nv12.data(), nv12.size() - missing},
                                   V4L2_PIX_FMT_NV12,
                                   width,
                                   height,
                                   width,
                                   {}};
        check(!converter.convert(raw, PixelFormat::NV12, frame));
    }
};

auto tEncoding = test("V4l2Frames/colourFields") = []
{
    auto format = v4l2_pix_format {};
    format.pixelformat = V4L2_PIX_FMT_YUYV;
    format.colorspace = V4L2_COLORSPACE_SRGB;
    check(V4l2::encodingOf(format) == V4l2::YuvEncoding {YuvMatrix::BT601, false});

    format.colorspace = V4L2_COLORSPACE_REC709;
    check(V4l2::encodingOf(format) == V4l2::YuvEncoding {YuvMatrix::BT709, false});

    format.quantization = V4L2_QUANTIZATION_FULL_RANGE;
    format.ycbcr_enc = V4L2_YCBCR_ENC_601;
    check(V4l2::encodingOf(format) == V4l2::YuvEncoding {YuvMatrix::BT601, true});

    format = {};
    format.pixelformat = V4L2_PIX_FMT_MJPEG;
    format.colorspace = V4L2_COLORSPACE_SRGB;
    check(V4l2::encodingOf(format) == V4l2::YuvEncoding {YuvMatrix::BT601, true});

    format.quantization = V4L2_QUANTIZATION_LIM_RANGE;
    check(V4l2::encodingOf(format) == V4l2::YuvEncoding {YuvMatrix::BT601, false});
};

auto tDescribe = test("V4l2Frames/describesOnlyPossibleFrames") = []
{
    auto format = v4l2_pix_format {};
    auto frame = V4l2::RawFrame {};
    format.pixelformat = V4L2_PIX_FMT_YUYV;
    format.width = 640;
    format.height = 480;

    check(V4l2::describeRawFrame(format, frame));
    check(frame.bytesPerRow == 1280);

    format.bytesperline = 1344;
    check(V4l2::describeRawFrame(format, frame));
    check(frame.bytesPerRow == 1344);

    format.width = 1u << 30;
    check(!V4l2::describeRawFrame(format, frame));

    format.width = 640;
    format.pixelformat = V4L2_PIX_FMT_SBGGR10;
    check(!V4l2::describeRawFrame(format, frame));
};
} // namespace CameraTests::V4l2FramesTests
