#pragma once

#include <eacp/Core/Utils/Containers.h>

#include <string>
#include <string_view>

// UTF-8 in and out for this module's int-indexed seams, over Strings' strict
// decoder and encoder.
namespace eacp::Text
{
// Writes `codepoint` as UTF-8 into `into`, which holds at least four bytes,
// and returns how many it used. A surrogate or a value past U+10FFFF is U+FFFD.
int encodeUtf8(char32_t codepoint, char* into);

// Strings::decodeUtf8 with an int index.
char32_t decodeUtf8(std::string_view text, int& index);

// UTF-16 for a platform shaper, with the byte of the text each unit came from
// and one more entry, the text's size, at the end.
struct Utf16Text
{
    std::u16string units;
    Vector<int> byteOf;
};

Utf16Text toUtf16WithByteOffsets(std::string_view text);
} // namespace eacp::Text
