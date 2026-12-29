#pragma once

#include <eacp/Core/Utils/Common.h>

#include <cstdint>
#include <optional>

namespace eacp::Video::Mp4
{
// Calls `visit(nal)` for each NAL unit of an MP4 sample; false when the lengths do
// not add up to the sample.
template <typename Visitor>
bool visitNals(Span<const std::uint8_t> sample,
               int lengthPrefixSize,
               Visitor&& visit)
{
    auto remaining = sample;

    while (!remaining.empty())
    {
        if (remaining.size() < lengthPrefixSize)
            return false;

        auto length = std::uint32_t {0};

        for (auto byte: remaining.first(lengthPrefixSize))
            length = length << 8 | byte;

        remaining = remaining.subspan(lengthPrefixSize);

        if (length > static_cast<std::uint32_t>(remaining.size()))
            return false;

        auto size = static_cast<int>(length);

        if (size > 0)
            visit(remaining.first(size));

        remaining = remaining.subspan(size);
    }

    return true;
}

bool isBSlice(Span<const std::uint8_t> nal);

void appendAnnexB(Span<const std::uint8_t> nal, Vector<std::uint8_t>& out);

struct AvcConfig
{
    int lengthPrefixSize = 0;

    // Annex B, every SPS and then every PPS; empty when they are in the samples.
    Vector<std::uint8_t> parameterSets;

    Vector<std::uint8_t> firstSps;
};

std::optional<AvcConfig> parseAvcConfig(Span<const std::uint8_t> avcC);

struct AvcPictureFormat
{
    int profile = 0;

    // 0 is monochrome, 1 is 4:2:0.
    int chromaFormat = 1;

    int lumaBitDepth = 8;
    int chromaBitDepth = 8;
    bool interlaced = false;

    std::int64_t macroblocks = 0;

    // After cropping.
    int width = 0;
    int height = 0;

    // A matrix_coefficients value; 2 means unspecified.
    int colourMatrix = 2;
    std::optional<bool> fullRange;
};

std::optional<AvcPictureFormat> parseSps(Span<const std::uint8_t> nal);
} // namespace eacp::Video::Mp4
