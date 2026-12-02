#include "Utf8.h"

#include <eacp/Core/Utils/Strings.h>

#include <algorithm>

namespace eacp::Text
{
int encodeUtf8(char32_t codepoint, char* into)
{
    auto encoded = std::string {};
    Strings::appendUtf8(encoded, codepoint);
    std::copy(encoded.begin(), encoded.end(), into);
    return (int) encoded.size();
}

char32_t decodeUtf8(std::string_view text, int& index)
{
    auto position = static_cast<std::size_t>(index);
    const auto codepoint = Strings::decodeUtf8(text, position);
    index = static_cast<int>(position);
    return codepoint;
}

Utf16Text toUtf16WithByteOffsets(std::string_view text)
{
    auto result = Utf16Text {};
    result.units.reserve(text.size());
    result.byteOf.reserve(text.size() + 1);

    for (auto index = std::size_t {0}; index < text.size();)
    {
        const auto start = (int) index;
        const auto unitsBefore = result.units.size();
        Strings::appendUtf16(result.units, Strings::decodeUtf8(text, index));

        for (auto unit = unitsBefore; unit < result.units.size(); ++unit)
            result.byteOf.add(start);
    }

    result.byteOf.add((int) text.size());

    return result;
}
} // namespace eacp::Text
