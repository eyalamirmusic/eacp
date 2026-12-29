#include "MotionJpeg-Linux.h"

#include <cstring>

#if defined(__aarch64__)
#define STBI_NEON
#endif

#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_MAX_DIMENSIONS 16400
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

namespace eacp::Cameras::V4l2
{
namespace
{
constexpr auto maxJpegBytes = 64 * 1024 * 1024;

// A frame may be coded with up to a 4:1:1 MCU of rows or columns to spare.
constexpr auto maxCodedPadding = 31;

// One interleaved scan, or one per component.
constexpr auto mostBaselineScans = 3;

constexpr auto markerPrefix = std::uint8_t {0xFF};
constexpr auto startOfImage = std::uint8_t {0xD8};
constexpr auto endOfImage = std::uint8_t {0xD9};
constexpr auto startOfScan = std::uint8_t {0xDA};
constexpr auto defineHuffman = std::uint8_t {0xC4};
constexpr auto baselineFrame = std::uint8_t {0xC0};
constexpr auto extendedFrame = std::uint8_t {0xC1};
constexpr auto temporary = std::uint8_t {0x01};

// ITU-T T.81 Annex K.3 as one DHT segment.
constexpr std::uint8_t standardHuffmanTables[] = {
    0xFF, 0xC4, 0x01, 0xA2,

    0x00, 0x00, 0x01, 0x05, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
    0x09, 0x0A, 0x0B,

    0x10, 0x00, 0x02, 0x01, 0x03, 0x03, 0x02, 0x04, 0x03, 0x05, 0x05, 0x04, 0x04,
    0x00, 0x00, 0x01, 0x7D, 0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21,
    0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07, 0x22, 0x71, 0x14, 0x32, 0x81, 0x91,
    0xA1, 0x08, 0x23, 0x42, 0xB1, 0xC1, 0x15, 0x52, 0xD1, 0xF0, 0x24, 0x33, 0x62,
    0x72, 0x82, 0x09, 0x0A, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x25, 0x26, 0x27, 0x28,
    0x29, 0x2A, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A, 0x43, 0x44, 0x45, 0x46,
    0x47, 0x48, 0x49, 0x4A, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5A, 0x63,
    0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6A, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78,
    0x79, 0x7A, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8A, 0x92, 0x93, 0x94,
    0x95, 0x96, 0x97, 0x98, 0x99, 0x9A, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8,
    0xA9, 0xAA, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0xB9, 0xBA, 0xC2, 0xC3,
    0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7,
    0xD8, 0xD9, 0xDA, 0xE1, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7, 0xE8, 0xE9, 0xEA,
    0xF1, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF8, 0xF9, 0xFA,

    0x01, 0x00, 0x03, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
    0x09, 0x0A, 0x0B,

    0x11, 0x00, 0x02, 0x01, 0x02, 0x04, 0x04, 0x03, 0x04, 0x07, 0x05, 0x04, 0x04,
    0x00, 0x01, 0x02, 0x77, 0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31,
    0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71, 0x13, 0x22, 0x32, 0x81, 0x08, 0x14,
    0x42, 0x91, 0xA1, 0xB1, 0xC1, 0x09, 0x23, 0x33, 0x52, 0xF0, 0x15, 0x62, 0x72,
    0xD1, 0x0A, 0x16, 0x24, 0x34, 0xE1, 0x25, 0xF1, 0x17, 0x18, 0x19, 0x1A, 0x26,
    0x27, 0x28, 0x29, 0x2A, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A, 0x43, 0x44, 0x45,
    0x46, 0x47, 0x48, 0x49, 0x4A, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5A,
    0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6A, 0x73, 0x74, 0x75, 0x76, 0x77,
    0x78, 0x79, 0x7A, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8A, 0x92,
    0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9A, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6,
    0xA7, 0xA8, 0xA9, 0xAA, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0xB9, 0xBA,
    0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xD2, 0xD3, 0xD4, 0xD5,
    0xD6, 0xD7, 0xD8, 0xD9, 0xDA, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7, 0xE8, 0xE9,
    0xEA, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF8, 0xF9, 0xFA};

static_assert(sizeof(standardHuffmanTables) == 2 + 0x01A2);

bool isRestart(std::uint8_t marker)
{
    return marker >= 0xD0 && marker <= 0xD7;
}

bool isUnsupportedFrame(std::uint8_t marker)
{
    constexpr auto arithmeticConditioning = std::uint8_t {0xCC};

    return marker >= 0xC2 && marker <= 0xCF && marker != defineHuffman
           && marker != arithmeticConditioning;
}

// The offset of the next marker's prefix after entropy-coded data, or the size.
int skipEntropyData(Span<const std::uint8_t> data, int position)
{
    auto size = (int) data.size();

    while (position + 1 < size)
    {
        const auto* found = static_cast<const std::uint8_t*>(std::memchr(
            data.data() + position, markerPrefix, (std::size_t) (size - position)));

        if (found == nullptr)
            return size;

        position = (int) (found - data.data());

        if (position + 1 >= size)
            return size;

        auto next = found[1];

        if (next != 0 && next != markerPrefix && !isRestart(next))
            return position;

        position += next == markerPrefix ? 1 : 2;
    }

    return size;
}

struct DecodedJpeg
{
    DecodedJpeg()
    {
        std::memset(&jpeg, 0, sizeof(jpeg));
        std::memset(&context, 0, sizeof(context));
        jpeg.s = &context;
        stbi__setup_jpeg(&jpeg);
    }

    ~DecodedJpeg() { stbi__cleanup_jpeg(&jpeg); }

    DecodedJpeg(const DecodedJpeg&) = delete;
    DecodedJpeg& operator=(const DecodedJpeg&) = delete;

    bool decode(const std::uint8_t* data, int size)
    {
        stbi__start_mem(&context, data, size);

        if (stbi__decode_jpeg_image(&jpeg) == 0)
            return false;

        for (auto component = 0; component < context.img_n; ++component)
            if (jpeg.img_comp[component].data == nullptr)
                return false;

        return jpeg.scan_n > 0;
    }

    stbi__context context;
    stbi__jpeg jpeg;
};

void copyLuma(const DecodedJpeg& decoded, int width, int height, std::uint8_t* out)
{
    const auto& luma = decoded.jpeg.img_comp[0];

    for (auto y = 0; y < height; ++y)
        std::memcpy(out + (std::ptrdiff_t) y * width,
                    luma.data + (std::ptrdiff_t) y * luma.w2,
                    (std::size_t) width);
}

// Each output sample averages samplesX by samplesY of a plane's.
struct ChromaReduction
{
    int samplesX = 1;
    int samplesY = 1;
};

void copyChroma(const DecodedJpeg& decoded,
                int component,
                ChromaReduction reduction,
                int width,
                int height,
                std::uint8_t* out)
{
    const auto& plane = decoded.jpeg.img_comp[component];
    auto stride = (std::ptrdiff_t) plane.w2;
    auto lastRow = reduction.samplesY - 1;

    for (auto y = 0; y < height / 2; ++y)
    {
        const auto* upper = plane.data + y * reduction.samplesY * stride;
        const auto* lower = upper + lastRow * stride;
        auto* pairs = out + (std::ptrdiff_t) y * width + component - 1;

        if (reduction.samplesX == 1)
        {
            for (auto x = 0; x < width / 2; ++x)
                pairs[x * 2] = (std::uint8_t) ((upper[x] + lower[x] + 1) / 2);

            continue;
        }

        for (auto x = 0; x < width / 2; ++x)
            pairs[x * 2] = (std::uint8_t) ((upper[x * 2] + upper[x * 2 + 1]
                                            + lower[x * 2] + lower[x * 2 + 1] + 2)
                                           / 4);
    }
}

std::optional<int> samplesPerPair(int componentFactor, int largestFactor)
{
    if (componentFactor == largestFactor)
        return 2;

    if (componentFactor * 2 == largestFactor)
        return 1;

    return std::nullopt;
}

std::optional<ChromaReduction> reductionFor(const DecodedJpeg& decoded,
                                            int component)
{
    const auto& jpeg = decoded.jpeg;
    const auto& plane = jpeg.img_comp[component];

    auto samplesX = samplesPerPair(plane.h, jpeg.img_h_max);
    auto samplesY = samplesPerPair(plane.v, jpeg.img_v_max);

    if (!samplesX.has_value() || !samplesY.has_value())
        return std::nullopt;

    return ChromaReduction {*samplesX, *samplesY};
}

bool isFullResolutionLuma(const DecodedJpeg& decoded)
{
    const auto& jpeg = decoded.jpeg;

    return jpeg.img_comp[0].h == jpeg.img_h_max
           && jpeg.img_comp[0].v == jpeg.img_v_max;
}

bool isCodedSizeOf(int coded, int shown)
{
    return coded >= shown && coded - shown <= maxCodedPadding;
}
} // namespace

std::optional<JpegSummary> summariseJpeg(Span<const std::uint8_t> data)
{
    if (data.size() < 4 || data.size() > maxJpegBytes || data[0] != markerPrefix
        || data[1] != startOfImage)
        return std::nullopt;

    auto size = (int) data.size();
    auto summary = JpegSummary {};
    auto scans = 0;
    auto position = 2;

    while (position + 1 < size)
    {
        if (data[position] != markerPrefix)
            return std::nullopt;

        auto marker = data[position + 1];

        if (marker == markerPrefix)
        {
            ++position;
            continue;
        }

        if (marker == endOfImage)
        {
            if (scans == 0 || summary.width == 0 || summary.height == 0)
                return std::nullopt;

            summary.byteCount = position + 2;
            return summary;
        }

        if (marker == temporary || isRestart(marker))
        {
            position += 2;
            continue;
        }

        if (marker == 0 || marker == startOfImage || isUnsupportedFrame(marker)
            || position + 4 > size)
            return std::nullopt;

        auto length = data[position + 2] << 8 | data[position + 3];

        if (length < 2 || length > size - position - 2)
            return std::nullopt;

        if (marker == baselineFrame || marker == extendedFrame)
        {
            if (length < 8 || summary.width != 0)
                return std::nullopt;

            summary.height = data[position + 5] << 8 | data[position + 6];
            summary.width = data[position + 7] << 8 | data[position + 8];
        }

        if (marker == defineHuffman)
            summary.hasHuffmanTables = true;

        auto next = position + 2 + length;

        if (marker == startOfScan)
        {
            if (++scans > mostBaselineScans)
                return std::nullopt;

            if (scans == 1)
                summary.firstScanOffset = position;

            next = skipEntropyData(data, next);
        }

        position = next;
    }

    return std::nullopt;
}

bool MotionJpegDecoder::decodeToNv12(Span<const std::uint8_t> data,
                                     int width,
                                     int height,
                                     std::uint8_t* out)
{
    auto summary = summariseJpeg(data);

    if (!summary.has_value() || !isCodedSizeOf(summary->width, width)
        || !isCodedSizeOf(summary->height, height))
        return false;

    const auto* jpegBytes = data.data();
    auto byteCount = summary->byteCount;

    if (!summary->hasHuffmanTables)
    {
        constexpr auto tableBytes = (int) sizeof(standardHuffmanTables);
        auto beforeScan = summary->firstScanOffset;

        withTables.resize(byteCount + tableBytes);
        std::memcpy(withTables.data(), jpegBytes, (std::size_t) beforeScan);
        std::memcpy(
            withTables.data() + beforeScan, standardHuffmanTables, tableBytes);
        std::memcpy(withTables.data() + beforeScan + tableBytes,
                    jpegBytes + beforeScan,
                    (std::size_t) (byteCount - beforeScan));

        jpegBytes = withTables.data();
        byteCount += tableBytes;
    }

    auto decoded = std::make_unique<DecodedJpeg>();

    if (!decoded->decode(jpegBytes, byteCount) || !isFullResolutionLuma(*decoded))
        return false;

    auto evenWidth = width & ~1;
    auto evenHeight = height & ~1;
    auto* chroma = out + (std::ptrdiff_t) evenWidth * evenHeight;

    if (decoded->context.img_n == 1)
    {
        copyLuma(*decoded, evenWidth, evenHeight, out);
        std::memset(
            chroma, 128, (std::size_t) evenWidth * (std::size_t) evenHeight / 2);
        return true;
    }

    auto isYcbcr = decoded->context.img_n == 3 && decoded->jpeg.rgb != 3;

    if (!isYcbcr)
        return false;

    auto cb = reductionFor(*decoded, 1);
    auto cr = reductionFor(*decoded, 2);

    if (!cb.has_value() || !cr.has_value())
        return false;

    copyLuma(*decoded, evenWidth, evenHeight, out);
    copyChroma(*decoded, 1, *cb, evenWidth, evenHeight, chroma);
    copyChroma(*decoded, 2, *cr, evenWidth, evenHeight, chroma);
    return true;
}
} // namespace eacp::Cameras::V4l2
