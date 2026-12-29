#pragma once

#include <eacp/Core/Utils/Common.h>

#include <cstdint>

namespace eacp::Video::Mp4
{
enum class AvcNalType
{
    Slice = 1,
    IdrSlice = 5,
    SequenceParameterSet = 7,
    PictureParameterSet = 8,
    AccessUnitDelimiter = 9
};

// `nal` must not be empty.
constexpr bool isNalOfType(Span<const std::uint8_t> nal, AvcNalType type)
{
    return (nal[0] & 0x1F) == static_cast<int>(type);
}

// The NAL units between 3- or 4-byte start codes, as views into `accessUnit`.
Vector<Span<const std::uint8_t>> splitAnnexB(Span<const std::uint8_t> accessUnit);

// The SPS and PPS NAL units of one stream, without duplicates.
class AvcParameterSets
{
public:
    // False for a malformed set, or one that redefines an id already in use.
    bool add(Span<const std::uint8_t> nal);

    bool isComplete() const { return !sps.empty() && !pps.empty(); }

    // The payload of an avcC box, for 4-byte sample length prefixes.
    Vector<std::uint8_t> makeAvcConfig() const;

private:
    struct ParameterSet
    {
        std::uint32_t id = 0;
        Vector<std::uint8_t> bytes;
    };

    Vector<ParameterSet> sps;
    Vector<ParameterSet> pps;
};
} // namespace eacp::Video::Mp4
