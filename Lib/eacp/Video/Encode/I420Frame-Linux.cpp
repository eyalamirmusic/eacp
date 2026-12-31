#include "I420Frame-Linux.h"

#include <algorithm>

namespace eacp::Video
{
namespace
{
constexpr auto bytesPerPixel = 4;

struct Bgr
{
    int blue = 0;
    int green = 0;
    int red = 0;
};

// Weights in 256ths, summing to 220 for luma and to 0 for chroma so that greys
// stay neutral.
constexpr std::uint8_t toLuma(Bgr colour)
{
    auto scaled = 47 * colour.red + 157 * colour.green + 16 * colour.blue;
    return static_cast<std::uint8_t>(((scaled + 128) >> 8) + 16);
}

constexpr std::uint8_t toCb(Bgr colour)
{
    auto scaled = 112 * colour.blue - 86 * colour.green - 26 * colour.red;
    return static_cast<std::uint8_t>(((scaled + 128) >> 8) + 128);
}

constexpr std::uint8_t toCr(Bgr colour)
{
    auto scaled = 112 * colour.red - 102 * colour.green - 10 * colour.blue;
    return static_cast<std::uint8_t>(((scaled + 128) >> 8) + 128);
}

void convertLumaRow(const std::uint8_t* __restrict bgra,
                    std::uint8_t* __restrict luma,
                    int width)
{
    for (auto x = 0; x < width; ++x)
    {
        const auto* pixel = bgra + x * bytesPerPixel;
        luma[x] = toLuma({pixel[0], pixel[1], pixel[2]});
    }
}

struct ChromaRow
{
    std::uint8_t* cb = nullptr;
    std::uint8_t* cr = nullptr;
};

void convertChromaRow(const std::uint8_t* __restrict upper,
                      const std::uint8_t* __restrict lower,
                      ChromaRow out,
                      int width)
{
    auto* __restrict cb = out.cb;
    auto* __restrict cr = out.cr;
    auto pairs = width / 2;

    auto average = [&](int left, int right, int channel)
    {
        auto sum = upper[left + channel] + upper[right + channel]
                   + lower[left + channel] + lower[right + channel];
        return (sum + 2) >> 2;
    };

    auto averageColour = [&](int left, int right)
    {
        return Bgr {average(left, right, 0),
                    average(left, right, 1),
                    average(left, right, 2)};
    };

    for (auto x = 0; x < pairs; ++x)
    {
        auto left = x * 2 * bytesPerPixel;
        auto colour = averageColour(left, left + bytesPerPixel);
        cb[x] = toCb(colour);
        cr[x] = toCr(colour);
    }

    if (width % 2 != 0)
    {
        auto last = (width - 1) * bytesPerPixel;
        auto colour = averageColour(last, last);
        cb[pairs] = toCb(colour);
        cr[pairs] = toCr(colour);
    }
}
} // namespace

I420Frame::I420Frame(int widthToUse, int heightToUse)
    : width(widthToUse)
    , height(heightToUse)
{
    luma.resize(width * height);
    cb.resize(chromaWidth() * chromaHeight());
    cr.resize(chromaWidth() * chromaHeight());
}

void convertBgraToI420(const std::uint8_t* bgra, int bytesPerRow, I420Frame& frame)
{
    auto rowAt = [&](int y)
    { return bgra + static_cast<std::ptrdiff_t>(y) * bytesPerRow; };

    for (auto y = 0; y < frame.height; ++y)
        convertLumaRow(rowAt(y), frame.luma.data() + y * frame.width, frame.width);

    for (auto y = 0; y < frame.chromaHeight(); ++y)
    {
        auto offset = y * frame.chromaWidth();
        auto lowerRow = std::min(y * 2 + 1, frame.height - 1);

        convertChromaRow(rowAt(y * 2),
                         rowAt(lowerRow),
                         {frame.cb.data() + offset, frame.cr.data() + offset},
                         frame.width);
    }
}
} // namespace eacp::Video
