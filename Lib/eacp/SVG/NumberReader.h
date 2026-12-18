#pragma once

#include "Common.h"

namespace eacp::SVG
{

// The leading number of "50%" or "10px"; fallback when there is none.
float parseNumberOr(std::string_view text, float fallback);

struct NumberReader
{
    bool atEnd() const;
    char peek() const;
    void skipWhitespaceAndCommas();
    bool hasNumber();
    float readFloat();

    // A single '0' or '1' arc flag, which may run into the next number.
    bool readFlag();

    std::string_view src;
    int pos = 0;
};

} // namespace eacp::SVG
