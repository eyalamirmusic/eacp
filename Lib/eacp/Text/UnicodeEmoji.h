#pragma once

namespace eacp::Text
{
// Emoji_Presentation (UTS #51, Emoji 16.0) as sorted, inclusive ranges.
struct EmojiRange
{
    char32_t first;
    char32_t last;
};

inline constexpr int emojiPresentationRangeCount = 80;

extern const EmojiRange emojiPresentationRanges[emojiPresentationRangeCount];

inline constexpr char32_t emojiVariationSelector = 0xFE0F;
inline constexpr char32_t textVariationSelector = 0xFE0E;

bool hasEmojiPresentation(char32_t codepoint);

// `next` is the codepoint following, which is where a variation selector sits.
bool wantsEmojiPresentation(char32_t codepoint, char32_t next);
} // namespace eacp::Text
