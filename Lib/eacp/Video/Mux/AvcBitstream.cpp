#include "AvcBitstream.h"
#include "AvcBitReader.h"
#include "BoxWriter.h"

#include <algorithm>
#include <limits>

namespace eacp::Video::Mp4
{
namespace
{
constexpr auto startCodeSize = 3;
constexpr auto spsFixedHeaderSize = 4;
constexpr auto ppsHeaderSize = 1;
constexpr auto maxSpsCount = 31;
constexpr auto maxPpsCount = 255;

// The position of the next 00 00 01, or the size when there is none.
int findStartCode(Span<const std::uint8_t> bytes, int from)
{
    for (auto i = from; i + startCodeSize <= bytes.size(); ++i)
        if (bytes[i] == 0 && bytes[i + 1] == 0 && bytes[i + 2] == 1)
            return i;

    return bytes.size();
}

struct SpsChromaFormat
{
    std::uint32_t chromaFormat = 1;
    std::uint32_t lumaBitDepthMinus8 = 0;
    std::uint32_t chromaBitDepthMinus8 = 0;
};

bool profileHasChromaFormat(std::uint8_t profile)
{
    return profile == 100 || profile == 110 || profile == 122 || profile == 144;
}

SpsChromaFormat readChromaFormat(Span<const std::uint8_t> sps)
{
    constexpr auto separateColourPlanesFormat = 3u;

    auto reader = AvcBitReader {sps.subspan(spsFixedHeaderSize)};
    auto result = SpsChromaFormat {};
    reader.readExpGolomb();
    result.chromaFormat = reader.readExpGolomb().value_or(1);

    if (result.chromaFormat == separateColourPlanesFormat)
        reader.readBit();

    result.lumaBitDepthMinus8 = reader.readExpGolomb().value_or(0);
    result.chromaBitDepthMinus8 = reader.readExpGolomb().value_or(0);
    return result;
}
} // namespace

Vector<Span<const std::uint8_t>> splitAnnexB(Span<const std::uint8_t> accessUnit)
{
    auto nals = Vector<Span<const std::uint8_t>> {};
    auto startCode = findStartCode(accessUnit, 0);

    while (startCode < accessUnit.size())
    {
        auto begin = startCode + startCodeSize;
        auto next = findStartCode(accessUnit, begin);
        auto end = next;

        while (end > begin && accessUnit[end - 1] == 0)
            --end;

        if (end > begin)
            nals.push_back(accessUnit.subspan(begin, end - begin));

        startCode = next;
    }

    return nals;
}

bool AvcParameterSets::add(Span<const std::uint8_t> nal)
{
    auto isSps = isNalOfType(nal, AvcNalType::SequenceParameterSet);
    auto headerSize = isSps ? spsFixedHeaderSize : ppsHeaderSize;

    if (nal.size() <= headerSize
        || nal.size() > std::numeric_limits<std::uint16_t>::max())
        return false;

    auto id = AvcBitReader {nal.subspan(headerSize)}.readExpGolomb();

    if (!id)
        return false;

    auto& sets = isSps ? sps : pps;

    for (auto& set: sets)
        if (set.id == *id)
            return std::ranges::equal(set.bytes, nal);

    if (sets.size() == (isSps ? maxSpsCount : maxPpsCount))
        return false;

    auto set = ParameterSet {};
    set.id = *id;
    set.bytes.assign(nal.begin(), nal.end());
    sets.push_back(set);
    return true;
}

Vector<std::uint8_t> AvcParameterSets::makeAvcConfig() const
{
    constexpr auto fourByteLengths = std::uint8_t {0xFC | 3};

    if (!isComplete())
        return {};

    auto writer = BoxWriter {};

    auto writeSets = [&](const Vector<ParameterSet>& sets)
    {
        for (auto& set: sets)
        {
            writer.writeU16(static_cast<std::uint16_t>(set.bytes.size()));
            writer.writeBytes(set.bytes);
        }
    };

    auto& firstSps = sps[0].bytes;
    auto profile = firstSps[1];
    auto compatibility = firstSps[2];
    auto level = firstSps[3];

    writer.writeU8(1);
    writer.writeU8(profile);
    writer.writeU8(compatibility);
    writer.writeU8(level);
    writer.writeU8(fourByteLengths);
    writer.writeU8(static_cast<std::uint8_t>(0xE0 | sps.size()));
    writeSets(sps);
    writer.writeU8(static_cast<std::uint8_t>(pps.size()));
    writeSets(pps);

    if (profileHasChromaFormat(profile))
    {
        auto format = readChromaFormat(firstSps);
        writer.writeU8(static_cast<std::uint8_t>(0xFC | format.chromaFormat));
        writer.writeU8(static_cast<std::uint8_t>(0xF8 | format.lumaBitDepthMinus8));
        writer.writeU8(
            static_cast<std::uint8_t>(0xF8 | format.chromaBitDepthMinus8));
        writer.writeU8(0);
    }

    return writer.data();
}
} // namespace eacp::Video::Mp4
