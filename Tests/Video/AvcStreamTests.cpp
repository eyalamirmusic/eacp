#include "AvcSamples.h"

#include <NanoTest/NanoTest.h>

using namespace nano;

namespace AvcStreamTests
{
using namespace eacp;
using namespace VideoTests;

auto tReadsFormats = test("AvcStream/readsThePictureFormat") = []
{
    auto high = Video::Mp4::parseSps(highFullRangeBt601Sps);
    check(high.has_value());
    check(high->profile == 100);
    check(high->width == 640);
    check(high->height == 360);
    check(high->macroblocks == 40 * 23);
    check(high->chromaFormat == 1);
    check(high->lumaBitDepth == 8);
    check(!high->interlaced);
    check(high->colourMatrix == 6);
    check(high->fullRange == true);

    auto interlaced = Video::Mp4::parseSps(interlacedSps);
    check(interlaced.has_value());
    check(interlaced->interlaced);
    check(interlaced->width == 640);
    check(interlaced->height == 360);
    check(interlaced->colourMatrix == 2);
    check(!interlaced->fullRange.has_value());

    auto tenBit = Video::Mp4::parseSps(tenBitSps);
    check(tenBit.has_value());
    check(tenBit->lumaBitDepth == 10);
    check(tenBit->chromaBitDepth == 10);

    auto monochrome = Video::Mp4::parseSps(monochromeSps);
    check(monochrome.has_value());
    check(monochrome->chromaFormat == 0);
};

auto tRefusesCutSps = test("AvcStream/refusesACutParameterSet") = []
{
    constexpr auto bytesBeforeCropping = 10;
    auto sps = Span<const std::uint8_t> {highFullRangeBt601Sps};

    for (auto size = 0; size < bytesBeforeCropping; ++size)
        check(!Video::Mp4::parseSps(sps.first(size)).has_value());

    // Only the colour is lost with the last bytes.
    for (auto size = bytesBeforeCropping; size < sps.size(); ++size)
        if (auto format = Video::Mp4::parseSps(sps.first(size)))
            check(format->width == 640 && format->height == 360);
};

auto tReadsConfig = test("AvcStream/readsAvcConfigs") = []
{
    auto avcC = avcConfigWith(interlacedSps);
    auto config = Video::Mp4::parseAvcConfig(avcC);
    check(config.has_value());
    check(config->lengthPrefixSize == 4);
    check(config->firstSps == interlacedSps);
    check(config->parameterSets.size()
          == interlacedSps.size() + testPictureParameterSet.size() + 8);
};

auto tRefusesCutConfig = test("AvcStream/refusesACutAvcConfig") = []
{
    auto bytes = avcConfigWith(interlacedSps);
    auto avcC = Span<const std::uint8_t> {bytes};

    for (auto size = 0; size < avcC.size(); ++size)
        check(!Video::Mp4::parseAvcConfig(avcC.first(size)).has_value());
};

auto tFindsBSlices = test("AvcStream/tellsBSlicesApart") = []
{
    // first_mb_in_slice 0, then slice types 0 (P), 1 (B), 6 (B) and 7 (I).
    auto isB = [](std::uint8_t header, std::uint8_t firstByte)
    {
        auto nal = Vector<std::uint8_t> {header, firstByte, 0};
        return Video::Mp4::isBSlice(nal);
    };

    check(!isB(0x41, 0b1100'0000));
    check(isB(0x01, 0b1010'0000));
    check(isB(0x01, 0b1001'1100));
    check(!isB(0x41, 0b1000'1000));
    check(!isB(0x65, 0b1010'0000));
};

auto tVisitsNals = test("AvcStream/visitsLengthPrefixedNals") = []
{
    auto sizes = Vector<int> {};
    auto addSize = [&](Span<const std::uint8_t> nal)
    { sizes.push_back(nal.size()); };

    auto good = Vector<std::uint8_t> {0, 2, 0x65, 1, 0, 0, 0, 1, 0x41};
    check(Video::Mp4::visitNals(good, 2, addSize));
    check(sizes == Vector<int> {2, 1});

    auto tooLong = Vector<std::uint8_t> {0, 3, 0x65, 1};
    check(!Video::Mp4::visitNals(tooLong, 2, addSize));

    auto cutPrefix = Vector<std::uint8_t> {0, 1, 0x65, 0};
    check(!Video::Mp4::visitNals(cutPrefix, 2, addSize));

    auto hugeLength = Vector<std::uint8_t> {0xFF, 0xFF, 0xFF, 0xFF, 0x65};
    check(!Video::Mp4::visitNals(hugeLength, 4, addSize));
};
} // namespace AvcStreamTests
