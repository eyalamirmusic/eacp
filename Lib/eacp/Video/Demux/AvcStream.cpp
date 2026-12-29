#include "AvcStream.h"

#include "../Mux/AvcBitReader.h"
#include "../Mux/AvcBitstream.h"

#include <algorithm>
#include <array>

namespace eacp::Video::Mp4
{
namespace
{
// Level 6.2's longest side, which keeps the arithmetic on sizes in range.
constexpr auto maxMacroblocksPerSide = 1056u;

// Reads zeros once the data has run out, and latches !ok().
class SpsReader
{
public:
    explicit SpsReader(Span<const std::uint8_t> bytes)
        : reader(bytes)
    {
    }

    bool ok() const { return !failed; }

    std::uint32_t bits(int count) { return check(reader.readBits(count)); }
    bool flag() { return bits(1) != 0; }
    std::uint32_t expGolomb() { return check(reader.readExpGolomb()); }

    std::int32_t signedExpGolomb()
    {
        auto code = expGolomb();
        auto magnitude = static_cast<std::int32_t>(code / 2 + code % 2);
        return code % 2 == 1 ? magnitude : -magnitude;
    }

private:
    std::uint32_t check(std::optional<std::uint32_t> value)
    {
        failed = failed || !value;
        return value.value_or(0);
    }

    AvcBitReader reader;
    bool failed = false;
};

Vector<std::uint8_t> withoutEmulationPrevention(Span<const std::uint8_t> bytes)
{
    auto out = Vector<std::uint8_t> {};
    out.reserve(bytes.size());
    auto zeros = 0;

    for (auto byte: bytes)
    {
        if (zeros >= 2 && byte == 3)
        {
            zeros = 0;
            continue;
        }

        zeros = byte == 0 ? zeros + 1 : 0;
        out.push_back(byte);
    }

    return out;
}

bool hasChromaFormat(int profile)
{
    constexpr auto profiles =
        std::array {100, 110, 122, 244, 44, 83, 86, 118, 128, 138, 139, 134, 135};

    return std::ranges::find(profiles, profile) != profiles.end();
}

void skipScalingList(SpsReader& reader, int size)
{
    auto last = 8;
    auto next = 8;

    for (auto i = 0; i < size && reader.ok(); ++i)
    {
        if (next != 0)
            next = (last + reader.signedExpGolomb() % 256 + 256) % 256;

        last = next == 0 ? last : next;
    }
}

void readChromaFormat(SpsReader& reader, AvcPictureFormat& format)
{
    constexpr auto maxExtraBits = 6u;
    constexpr auto maxChromaFormat = 3u;

    auto chromaFormat = reader.expGolomb();

    if (chromaFormat == maxChromaFormat)
        reader.flag();

    format.chromaFormat =
        static_cast<int>(std::min(chromaFormat, maxChromaFormat + 1));
    format.lumaBitDepth =
        8 + static_cast<int>(std::min(reader.expGolomb(), maxExtraBits));
    format.chromaBitDepth =
        8 + static_cast<int>(std::min(reader.expGolomb(), maxExtraBits));

    reader.flag();
    auto hasScalingLists = reader.flag();
    auto listCount = chromaFormat == maxChromaFormat ? 12 : 8;

    for (auto list = 0; hasScalingLists && list < listCount; ++list)
        if (reader.flag())
            skipScalingList(reader, list < 6 ? 16 : 64);
}

void skipPictureOrder(SpsReader& reader)
{
    constexpr auto maxCycleLength = 255u;

    auto type = reader.expGolomb();

    if (type == 0)
        reader.expGolomb();

    if (type != 1)
        return;

    reader.flag();
    reader.expGolomb();
    reader.expGolomb();
    auto cycleLength = std::min(reader.expGolomb(), maxCycleLength);

    for (auto i = 0u; i < cycleLength; ++i)
        reader.expGolomb();
}

// Colour is the last thing read, so a cut-off VUI leaves it unspecified.
void readColour(SpsReader& reader, AvcPictureFormat& format)
{
    constexpr auto extendedAspectRatio = 255u;

    auto hasAspectRatio = reader.flag();

    if (hasAspectRatio && reader.bits(8) == extendedAspectRatio)
        reader.bits(32);

    auto hasOverscan = reader.flag();

    if (hasOverscan)
        reader.flag();

    auto hasSignalType = reader.flag();

    if (!hasSignalType)
        return;

    reader.bits(3);
    auto fullRange = reader.flag();
    auto hasColour = reader.flag();

    if (!reader.ok())
        return;

    format.fullRange = fullRange;

    if (!hasColour)
        return;

    reader.bits(16);
    auto matrix = reader.bits(8);

    if (reader.ok())
        format.colourMatrix = static_cast<int>(matrix);
}

template <typename AddSet>
bool readParameterSets(Span<const std::uint8_t>& remaining,
                       int count,
                       const AddSet& addSet)
{
    for (auto i = 0; i < count; ++i)
    {
        if (remaining.size() < 2)
            return false;

        auto size = remaining[0] << 8 | remaining[1];
        remaining = remaining.subspan(2);

        if (size == 0 || size > remaining.size())
            return false;

        addSet(remaining.first(size));
        remaining = remaining.subspan(size);
    }

    return true;
}
} // namespace

bool isBSlice(Span<const std::uint8_t> nal)
{
    constexpr auto bSliceType = 1u;
    constexpr auto sliceTypeCount = 5u;

    if (nal.empty() || !isNalOfType(nal, AvcNalType::Slice))
        return false;

    auto reader = AvcBitReader {nal.subspan(1)};
    auto firstMacroblock = reader.readExpGolomb();
    auto type = reader.readExpGolomb();
    return firstMacroblock && type && *type % sliceTypeCount == bSliceType;
}

void appendAnnexB(Span<const std::uint8_t> nal, Vector<std::uint8_t>& out)
{
    for (auto byte: {0, 0, 0, 1})
        out.push_back(static_cast<std::uint8_t>(byte));

    out.addFrom(nal);
}

std::optional<AvcConfig> parseAvcConfig(Span<const std::uint8_t> avcC)
{
    constexpr auto headerSize = 6;

    if (avcC.size() < headerSize || avcC[0] != 1)
        return {};

    auto config = AvcConfig {};
    config.lengthPrefixSize = (avcC[4] & 3) + 1;

    auto remaining = avcC.subspan(headerSize);

    auto addSps = [&](Span<const std::uint8_t> nal)
    {
        if (config.firstSps.empty())
            config.firstSps.assign(nal.begin(), nal.end());

        appendAnnexB(nal, config.parameterSets);
    };

    auto addPps = [&](Span<const std::uint8_t> nal)
    { appendAnnexB(nal, config.parameterSets); };

    if (!readParameterSets(remaining, avcC[5] & 0x1F, addSps) || remaining.empty())
        return {};

    auto ppsCount = int {remaining[0]};
    remaining = remaining.subspan(1);

    if (!readParameterSets(remaining, ppsCount, addPps))
        return {};

    return config;
}

std::optional<AvcPictureFormat> parseSps(Span<const std::uint8_t> nal)
{
    constexpr auto macroblockSize = 16;

    if (nal.empty() || !isNalOfType(nal, AvcNalType::SequenceParameterSet))
        return {};

    auto payload = withoutEmulationPrevention(nal.subspan(1));
    auto reader = SpsReader {payload};
    auto format = AvcPictureFormat {};

    format.profile = static_cast<int>(reader.bits(8));
    reader.bits(16);
    reader.expGolomb();

    if (hasChromaFormat(format.profile))
        readChromaFormat(reader, format);

    reader.expGolomb();
    skipPictureOrder(reader);
    reader.expGolomb();
    reader.flag();

    auto columns = reader.expGolomb();
    auto rows = reader.expGolomb();
    format.interlaced = !reader.flag();

    if (format.interlaced)
        reader.flag();

    reader.flag();

    if (!reader.ok() || columns >= maxMacroblocksPerSide
        || rows >= maxMacroblocksPerSide)
        return {};

    auto rowsPerUnit = format.interlaced ? 2 : 1;
    auto codedWidth = static_cast<int>(columns + 1) * macroblockSize;
    auto codedHeight = static_cast<int>(rows + 1) * macroblockSize * rowsPerUnit;
    format.macroblocks =
        std::int64_t {codedWidth / macroblockSize} * (codedHeight / macroblockSize);

    auto cropped = [&](int size, int unit)
    {
        auto before = std::int64_t {reader.expGolomb()};
        auto after = std::int64_t {reader.expGolomb()};
        return size - (before + after) * unit;
    };

    auto width = std::int64_t {codedWidth};
    auto height = std::int64_t {codedHeight};

    if (reader.flag())
    {
        auto halvesWidth = format.chromaFormat == 1 || format.chromaFormat == 2;
        auto halvesHeight = format.chromaFormat == 1;
        width = cropped(codedWidth, halvesWidth ? 2 : 1);
        height = cropped(codedHeight, (halvesHeight ? 2 : 1) * rowsPerUnit);
    }

    if (!reader.ok() || width <= 0 || height <= 0)
        return {};

    format.width = static_cast<int>(width);
    format.height = static_cast<int>(height);

    if (reader.flag())
        readColour(reader, format);

    return format;
}
} // namespace eacp::Video::Mp4
