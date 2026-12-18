#pragma once

#include <eacp/Core/Utils/Containers.h>

#include <cstdint>
#include <string_view>

namespace eacp::Text
{
// The Unicode Bidirectional Algorithm, UAX #9.
enum class BidiBaseDirection
{
    // P2/P3: the first strong character outside an isolate decides.
    Auto,
    LeftToRight,
    RightToLeft,
};

// The level of a codepoint X9 removes; it is left out of the visual order.
inline constexpr std::uint8_t bidiRemovedLevel = 0xFF;

// One level per input codepoint.
struct BidiLevels
{
    int paragraphLevel = 0;
    Vector<std::uint8_t> levels;
};

// P2-P3, X1-X10, W1-W7, N0-N2, I1-I2 and the L1 reset, over one paragraph.
BidiLevels bidiLevels(Span<const char32_t> text,
                      BidiBaseDirection base = BidiBaseDirection::Auto);

// L2: the indices of the codepoints the levels kept, left to right.
Vector<int> bidiVisualOrder(const BidiLevels& levels);

// Byte offsets into the UTF-8. Runs are contiguous and cover every byte.
struct BidiRun
{
    int begin = 0;
    int end = 0;
    int level = 0;

    constexpr bool isRightToLeft() const { return (level & 1) != 0; }
};

// The paragraph's runs in visual order, left to right.
Vector<BidiRun> bidiRuns(std::string_view text,
                         BidiBaseDirection base = BidiBaseDirection::Auto);

// True when the visual order is the logical one whatever the base direction.
bool isLeftToRightOnly(std::string_view text);

// L4, for a caller that places codepoints itself rather than through a shaper.
char32_t bidiMirroredAt(char32_t codepoint, int level);
} // namespace eacp::Text
