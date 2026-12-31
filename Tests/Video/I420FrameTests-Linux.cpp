#include "Common.h"

#include <eacp/Video/Encode/I420Frame-Linux.h>

using namespace nano;

namespace I420FrameTests
{
using namespace eacp;

struct KnownColour
{
    Array<std::uint8_t, 3> rgb;
    int luma = 0;
    int cb = 0;
    int cr = 0;
};

const auto knownColours = Vector<KnownColour> {
    {{0, 0, 0}, 16, 128, 128},
    {{255, 255, 255}, 235, 128, 128},
    {{128, 128, 128}, 126, 128, 128},
    {{255, 0, 0}, 63, 102, 240},
    {{0, 255, 0}, 173, 42, 26},
    {{0, 0, 255}, 32, 240, 118},
    {{255, 255, 0}, 219, 16, 138},
    {{0, 255, 255}, 188, 154, 16},
    {{255, 0, 255}, 78, 214, 230},
};

struct Bitmap
{
    Bitmap(int widthToUse, int heightToUse, int padding = 0)
        : width(widthToUse)
        , height(heightToUse)
        , bytesPerRow(widthToUse * 4 + padding)
    {
        bytes.resize(bytesPerRow * height, std::uint8_t {0xEE});
    }

    void set(int x, int y, const Array<std::uint8_t, 3>& rgb)
    {
        auto* pixel = bytes.data() + y * bytesPerRow + x * 4;
        pixel[0] = rgb[2];
        pixel[1] = rgb[1];
        pixel[2] = rgb[0];
        pixel[3] = 255;
    }

    void fill(const Array<std::uint8_t, 3>& rgb)
    {
        for (auto y = 0; y < height; ++y)
            for (auto x = 0; x < width; ++x)
                set(x, y, rgb);
    }

    Video::I420Frame converted() const
    {
        auto frame = Video::I420Frame {width, height};
        Video::convertBgraToI420(bytes.data(), bytesPerRow, frame);
        return frame;
    }

    int width = 0;
    int height = 0;
    int bytesPerRow = 0;
    Vector<std::uint8_t> bytes;
};

bool allNear(const Vector<std::uint8_t>& plane, int expected)
{
    return std::ranges::all_of(
        plane, [&](std::uint8_t value) { return std::abs(value - expected) <= 1; });
}

bool isSolid(const Video::I420Frame& frame, const KnownColour& colour)
{
    return allNear(frame.luma, colour.luma) && allNear(frame.cb, colour.cb)
           && allNear(frame.cr, colour.cr);
}

auto tKnownColours = test("I420Frame/knownColoursAreBt709LimitedRange") = []
{
    for (auto& colour: knownColours)
    {
        auto bitmap = Bitmap {38, 6};
        bitmap.fill(colour.rgb);
        check(isSolid(bitmap.converted(), colour));
    }
};

auto tGreysAreNeutral = test("I420Frame/everyGreyIsNeutral") = []
{
    auto wrong = 0;

    for (auto level = 0; level < 256; ++level)
    {
        auto grey = static_cast<std::uint8_t>(level);
        auto bitmap = Bitmap {2, 2};
        bitmap.fill({grey, grey, grey});

        auto frame = bitmap.converted();
        auto expected = 16.0 + level * 219.0 / 255.0;

        if (frame.cb[0] != 128 || frame.cr[0] != 128
            || std::abs(frame.luma[0] - expected) > 1.0)
            ++wrong;
    }

    check(wrong == 0);
};

auto tOddSizesAndPadding = test("I420Frame/oddSizesAndPaddedRows") = []
{
    auto colour = knownColours[3];

    for (auto width: {1, 2, 3, 17, 33, 35})
    {
        for (auto height: {1, 2, 3, 5})
        {
            auto bitmap = Bitmap {width, height, 20};
            bitmap.fill(colour.rgb);
            auto frame = bitmap.converted();

            check(frame.luma.size() == width * height);
            check(frame.cb.size() == ((width + 1) / 2) * ((height + 1) / 2));
            check(frame.cr.size() == frame.cb.size());
            check(isSolid(frame, colour));
        }
    }
};

auto tPlacement = test("I420Frame/pixelsLandInPlaceAndChromaIsAveraged") = []
{
    auto red = knownColours[3];
    auto blue = knownColours[5];
    auto bitmap = Bitmap {5, 3, 8};
    bitmap.fill({0, 0, 0});

    bitmap.set(0, 0, red.rgb);
    bitmap.set(0, 1, red.rgb);
    bitmap.set(4, 2, blue.rgb);

    auto frame = bitmap.converted();

    check(std::abs(frame.luma[0] - red.luma) <= 1);
    check(frame.luma[1] == 16);
    check(std::abs(frame.luma[5] - red.luma) <= 1);
    check(std::abs(frame.luma[14] - blue.luma) <= 1);

    check(std::abs(frame.cr[0] - (red.cr + 128) / 2) <= 1);
    check(frame.cr[1] == 128);
    check(std::abs(frame.cb[5] - blue.cb) <= 1);
    check(frame.cb[4] == 128);
};
} // namespace I420FrameTests
