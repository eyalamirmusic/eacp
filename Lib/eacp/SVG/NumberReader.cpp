#include "NumberReader.h"

#include <eacp/Core/Utils/Strings.h>

namespace eacp::SVG
{

namespace
{
bool isNumberStart(char c)
{
    return Strings::isAsciiDigit(c) || c == '-' || c == '+' || c == '.';
}

// The number at pos, which moves past it; an 'e' with no digits after it is
// consumed but left out of the returned text.
std::string_view scanNumber(std::string_view src, int& pos)
{
    auto atEnd = [&] { return pos >= (int) src.size(); };
    auto peek = [&] { return src[(size_t) pos]; };
    auto skipDigits = [&]
    {
        while (!atEnd() && Strings::isAsciiDigit(peek()))
            ++pos;
    };

    const auto start = pos;

    if (!atEnd() && (peek() == '-' || peek() == '+'))
        ++pos;

    skipDigits();

    if (!atEnd() && peek() == '.')
    {
        ++pos;
        skipDigits();
    }

    auto end = pos;

    if (!atEnd() && (peek() == 'e' || peek() == 'E'))
    {
        ++pos;
        if (!atEnd() && (peek() == '-' || peek() == '+'))
            ++pos;

        const auto exponentDigits = pos;
        skipDigits();

        if (pos > exponentDigits)
            end = pos;
    }

    return src.substr((size_t) start, (size_t) (end - start));
}

std::optional<float> parseScanned(std::string_view number)
{
    if (number.starts_with('+'))
        number.remove_prefix(1);

    return Strings::tryParse<float>(number);
}
} // namespace

float parseNumberOr(std::string_view text, float fallback)
{
    auto pos = 0;
    return parseScanned(scanNumber(Strings::trimmedView(text), pos))
        .value_or(fallback);
}

bool NumberReader::atEnd() const
{
    return pos >= (int) src.size();
}

char NumberReader::peek() const
{
    return src[(size_t) pos];
}

void NumberReader::skipWhitespaceAndCommas()
{
    while (!atEnd() && (Strings::isAsciiSpace(peek()) || peek() == ','))
        ++pos;
}

bool NumberReader::hasNumber()
{
    skipWhitespaceAndCommas();
    return !atEnd() && isNumberStart(peek());
}

bool NumberReader::readFlag()
{
    skipWhitespaceAndCommas();

    if (!atEnd() && (peek() == '0' || peek() == '1'))
        return src[(size_t) pos++] == '1';

    // Not what the grammar allows, but a document that writes "0.0" where a flag
    // belongs means false by it, and refusing to read the number would put every
    // later coordinate of the command one place out.
    return readFloat() != 0.f;
}

float NumberReader::readFloat()
{
    skipWhitespaceAndCommas();
    return parseScanned(scanNumber(src, pos)).value_or(0.f);
}

} // namespace eacp::SVG
