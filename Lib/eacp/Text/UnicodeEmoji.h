#pragma once

namespace eacp::Text
{
// The Unicode Emoji_Presentation property (UTS #51), from emoji-data.txt of
// Unicode 16.0 (Emoji 16.0), as sorted, merged, inclusive ranges. These are
// the codepoints a font is expected to draw in colour with no variation
// selector; every other emoji codepoint defaults to text presentation until
// U+FE0F asks otherwise. The data lives in UnicodeEmoji.cpp.
struct EmojiRange
{
    char32_t first;
    char32_t last;
};

inline constexpr int emojiPresentationRangeCount = 80;

extern const EmojiRange emojiPresentationRanges[emojiPresentationRangeCount];

// U+FE0F VARIATION SELECTOR-16 asks for emoji presentation, U+FE0E
// VARIATION SELECTOR-15 for text presentation.
inline constexpr char32_t emojiVariationSelector = 0xFE0F;
inline constexpr char32_t textVariationSelector = 0xFE0E;

bool hasEmojiPresentation(char32_t codepoint);

// `next` is the codepoint following, which is where a variation selector sits.
bool wantsEmojiPresentation(char32_t codepoint, char32_t next);
} // namespace eacp::Text
