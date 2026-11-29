#pragma once

#include <string_view>

// UTF-8 in and out, for the seams of this module that speak codepoints: the
// atlas shaping one codepoint on its own, and the platform shapers walking a
// string into the UTF-16 their text engines take.
namespace eacp::Text
{
// Writes `codepoint` as UTF-8 into `into`, which holds at least four bytes,
// and returns how many it used.
int encodeUtf8(char32_t codepoint, char* into);

// Decodes one UTF-8 sequence starting at `index`, advancing it past what was
// consumed. Malformed bytes yield U+FFFD and advance by one, so a bad byte
// costs one replacement glyph rather than desynchronising the rest of the line.
char32_t decodeUtf8(std::string_view text, int& index);
} // namespace eacp::Text
