#pragma once

#include <eacp/Core/Utils/Containers.h>

#include <string>
#include <string_view>

namespace eacp::Text
{
// `into` holds at least four bytes. Returns the bytes used; a surrogate or a
// value past U+10FFFF is written as U+FFFD.
int encodeUtf8(char32_t codepoint, char* into);

char32_t decodeUtf8(std::string_view text, int& index);

// byteOf has one entry per unit, then the text's size.
struct Utf16Text
{
    std::u16string units;
    Vector<int> byteOf;
};

Utf16Text toUtf16WithByteOffsets(std::string_view text);
} // namespace eacp::Text
