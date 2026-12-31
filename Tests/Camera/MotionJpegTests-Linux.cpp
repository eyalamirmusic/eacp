#include "LinuxCommon.h"

#include <array>
#include <bit>

using namespace nano;
using eacp::Span;

namespace CameraTests
{
namespace
{
struct HuffmanCode
{
    int bits = 0;
    int length = 0;
};

constexpr HuffmanCode lumaDcCodes[] = {{0b00, 2},
                                       {0b010, 3},
                                       {0b011, 3},
                                       {0b100, 3},
                                       {0b101, 3},
                                       {0b110, 3},
                                       {0b1110, 4},
                                       {0b11110, 5},
                                       {0b111110, 6},
                                       {0b1111110, 7},
                                       {0b11111110, 8}};

constexpr HuffmanCode chromaDcCodes[] = {{0b00, 2},
                                         {0b01, 2},
                                         {0b10, 2},
                                         {0b110, 3},
                                         {0b1110, 4},
                                         {0b11110, 5},
                                         {0b111110, 6},
                                         {0b1111110, 7},
                                         {0b11111110, 8},
                                         {0b111111110, 9},
                                         {0b1111111110, 10}};

constexpr auto lumaEndOfBlock = HuffmanCode {0b1010, 4};
constexpr auto chromaEndOfBlock = HuffmanCode {0b00, 2};

class EntropyWriter
{
public:
    explicit EntropyWriter(Bytes& bytesToUse)
        : bytes(bytesToUse)
    {
    }

    void write(HuffmanCode code)
    {
        for (auto bit = code.length - 1; bit >= 0; --bit)
            writeBit((code.bits >> bit) & 1);
    }

    void writeDcDifference(int difference, Span<const HuffmanCode> codes)
    {
        auto length = (int) std::bit_width((unsigned) std::abs(difference));
        auto bits = difference < 0 ? difference + (1 << length) - 1 : difference;

        write(codes[length]);
        write({bits, length});
    }

    void flush()
    {
        while (pendingCount != 0)
            writeBit(1);
    }

private:
    void writeBit(int bit)
    {
        pending = pending << 1 | bit;

        if (++pendingCount < 8)
            return;

        bytes.add((std::uint8_t) pending);

        if (pending == 0xFF)
            bytes.add(0);

        pending = 0;
        pendingCount = 0;
    }

    Bytes& bytes;
    int pending = 0;
    int pendingCount = 0;
};

void append(Bytes& bytes, std::initializer_list<int> values)
{
    for (auto value: values)
        bytes.add((std::uint8_t) value);
}

void appendQuantisationOfOne(Bytes& bytes, int table)
{
    append(bytes, {0xFF, 0xDB, 0, 67, table});

    for (auto entry = 0; entry < 64; ++entry)
        bytes.add(1);
}

Bytes withoutHuffmanTables(const Bytes& jpeg)
{
    auto result = Bytes {};
    append(result, {0xFF, 0xD8});

    auto position = 2;

    while (position + 4 <= jpeg.size() && jpeg[position + 1] != 0xDA)
    {
        auto length = 2 + (jpeg[position + 2] << 8 | jpeg[position + 3]);

        if (jpeg[position + 1] != 0xC4)
            for (auto offset = 0; offset < length; ++offset)
                result.add(jpeg[position + offset]);

        position += length;
    }

    for (; position < jpeg.size(); ++position)
        result.add(jpeg[position]);

    return result;
}

Bytes encodedSolid(int width, int height, Rgb color, float quality)
{
    auto image = eacp::Graphics::Image {};
    auto* pixels = image.prepareForOverwrite(width, height);

    for (auto pixel = 0; pixel < width * height; ++pixel)
    {
        pixels[pixel * 4] = (std::uint8_t) color.r;
        pixels[pixel * 4 + 1] = (std::uint8_t) color.g;
        pixels[pixel * 4 + 2] = (std::uint8_t) color.b;
        pixels[pixel * 4 + 3] = 255;
    }

    auto encoded = image.toJpeg(quality);
    auto bytes = Bytes {};
    bytes.resize((int) encoded.size());
    std::copy(encoded.begin(), encoded.end(), bytes.begin());
    return bytes;
}

bool decodesTo(const Bytes& jpeg, int width, int height, Rgb color)
{
    auto raw = V4l2::RawFrame {
        jpeg, V4L2_PIX_FMT_MJPEG, width, height, 0, V4l2::YuvEncoding {}};
    auto converter = V4l2::FrameConverter {};
    auto frame = V4l2::PackedFrame {};

    return converter.convert(raw, eacp::Cameras::PixelFormat::BGRA8, frame)
           && isSolidBgra(frame.pixels, width & ~1, height & ~1, color, 3);
}

bool isRejected(const Bytes& jpeg, int width, int height)
{
    auto out = Bytes {};
    out.resize(width * height * 3 / 2);
    return !V4l2::MotionJpegDecoder {}.decodeToNv12(jpeg, width, height, out.data());
}

constexpr auto brick = Rgb {180, 60, 40};
constexpr auto quarterChromaQuality = 0.9f;
constexpr auto fullChromaQuality = 1.0f;
} // namespace

Bytes solidJpeg422(int width, int height, int luma, int cb, int cr)
{
    auto jpeg = Bytes {};

    append(jpeg, {0xFF, 0xD8});
    appendQuantisationOfOne(jpeg, 0);
    append(jpeg, {0xFF, 0xC0, 0, 17, 8});
    append(jpeg, {height >> 8, height & 0xFF, width >> 8, width & 0xFF, 3});
    append(jpeg, {1, 0x21, 0, 2, 0x11, 0, 3, 0x11, 0});
    append(jpeg, {0xFF, 0xDA, 0, 12, 3, 1, 0x00, 2, 0x11, 3, 0x11, 0, 63, 0});

    auto writer = EntropyWriter {jpeg};
    auto units = ((width + 15) / 16) * ((height + 7) / 8);

    for (auto unit = 0; unit < units; ++unit)
    {
        auto difference = [&](int level)
        { return unit == 0 ? (level - 128) * 8 : 0; };

        writer.writeDcDifference(difference(luma), lumaDcCodes);
        writer.write(lumaEndOfBlock);
        writer.writeDcDifference(0, lumaDcCodes);
        writer.write(lumaEndOfBlock);

        for (auto chroma: {cb, cr})
        {
            writer.writeDcDifference(difference(chroma), chromaDcCodes);
            writer.write(chromaEndOfBlock);
        }
    }

    writer.flush();
    append(jpeg, {0xFF, 0xD9});
    return jpeg;
}

auto tJpegWithTables = test("MotionJpeg/decodesAFrameWithHuffmanTables") = []
{
    for (auto quality: {quarterChromaQuality, fullChromaQuality})
    {
        auto jpeg = encodedSolid(64, 48, brick, quality);
        auto summary = V4l2::summariseJpeg(jpeg);

        check(summary.has_value() && summary->hasHuffmanTables);
        check(decodesTo(jpeg, 64, 48, brick));
    }
};

auto tJpegWithoutTables = test("MotionJpeg/insertsMissingHuffmanTables") = []
{
    for (auto quality: {quarterChromaQuality, fullChromaQuality})
    {
        auto jpeg = withoutHuffmanTables(encodedSolid(64, 48, brick, quality));
        auto summary = V4l2::summariseJpeg(jpeg);

        check(summary.has_value() && !summary->hasHuffmanTables);
        check(decodesTo(jpeg, 64, 48, brick));
    }
};

auto tJpeg422 = test("MotionJpeg/decodesHalfWidthChroma") = []
{
    auto jpeg = solidJpeg422(48, 24, 76, 85, 255);
    auto nv12 = Bytes {};
    nv12.resize(48 * 24 * 3 / 2);

    check(V4l2::MotionJpegDecoder {}.decodeToNv12(jpeg, 48, 24, nv12.data()));
    check(isSolidNv12(nv12, 48, 24, 76, 85, 255, 1));
    check(decodesTo(jpeg, 48, 24, {254, 0, 0}));
};

auto tJpegOddSize = test("MotionJpeg/dropsAnOddLastRowAndColumn") = []
{
    check(decodesTo(solidJpeg422(37, 21, 76, 85, 255), 37, 21, {254, 0, 0}));
    check(
        decodesTo(encodedSolid(37, 21, brick, quarterChromaQuality), 37, 21, brick));
};

auto tJpegTrailing = test("MotionJpeg/ignoresBytesAfterTheEndMarker") = []
{
    auto jpeg = solidJpeg422(48, 24, 76, 85, 255);
    jpeg.resize(jpeg.size() + 500, 0);

    check(decodesTo(jpeg, 48, 24, {254, 0, 0}));
};

auto tJpegCodedPadding = test("MotionJpeg/cropsARoundedUpCodedSize") = []
{
    auto jpeg = solidJpeg422(64, 48, 76, 85, 255);

    check(decodesTo(jpeg, 64, 40, {254, 0, 0}));
    check(isRejected(jpeg, 80, 48));
    check(isRejected(jpeg, 16, 16));
};

auto tJpegTruncated = test("MotionJpeg/rejectsEveryTruncation") = []
{
    auto jpeg = encodedSolid(32, 32, brick, quarterChromaQuality);

    for (auto size = 0; size < jpeg.size(); ++size)
    {
        auto cut = Bytes {};
        cut.resize(size);
        std::copy_n(jpeg.begin(), size, cut.begin());
        check(isRejected(cut, 32, 32));
    }
};

auto tJpegCorrupt = test("MotionJpeg/survivesCorruptBytes") = []
{
    auto sources = std::array {
        encodedSolid(48, 32, brick, quarterChromaQuality),
        withoutHuffmanTables(encodedSolid(48, 32, brick, quarterChromaQuality)),
        solidJpeg422(48, 32, 76, 85, 255)};
    auto out = Bytes {};
    out.resize(48 * 32 * 3 / 2);
    auto decoder = V4l2::MotionJpegDecoder {};
    auto finished = 0;

    for (const auto& source: sources)
    {
        for (auto position = 0; position < source.size(); ++position)
        {
            for (auto value: {0x00, 0x11, 0x7F, 0xC4, 0xDA, 0xFF})
            {
                auto damaged = source;
                damaged[position] = (std::uint8_t) value;
                decoder.decodeToNv12(damaged, 48, 32, out.data());
                ++finished;
            }
        }
    }

    check(finished > 0);
};

auto tJpegProgressive = test("MotionJpeg/rejectsProgressiveFrames") = []
{
    auto jpeg = solidJpeg422(48, 24, 76, 85, 255);

    for (auto position = 0; position + 1 < jpeg.size(); ++position)
        if (jpeg[position] == 0xFF && jpeg[position + 1] == 0xC0)
            jpeg[position + 1] = 0xC2;

    check(isRejected(jpeg, 48, 24));
};
} // namespace CameraTests
