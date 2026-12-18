#pragma once

#include <cstdint>

namespace eacp::Text
{
// The UAX #9 tables of Unicode 16.0, sorted for binary search.
enum class BidiClass : std::uint8_t
{
    L,
    R,
    AL,
    EN,
    ES,
    ET,
    AN,
    CS,
    NSM,
    BN,
    B,
    S,
    WS,
    ON,
    LRE,
    LRO,
    RLE,
    RLO,
    PDF,
    LRI,
    RLI,
    FSI,
    PDI,
};

enum class BidiBracketType : std::uint8_t
{
    None,
    Open,
    Close,
};

namespace BidiTable
{
using enum BidiClass;
using enum BidiBracketType;

struct ClassRange
{
    char32_t first;
    char32_t last;
    BidiClass value;
};

struct MirrorPair
{
    char32_t codepoint;
    char32_t mirrored;
};

struct BracketPair
{
    char32_t codepoint;
    char32_t paired;
    BidiBracketType type;
};

inline constexpr int classRangeCount = 745;
inline constexpr int mirrorPairCount = 428;
inline constexpr int bracketPairCount = 128;

// A codepoint in no range is L.
extern const ClassRange classRanges[classRangeCount];
extern const MirrorPair mirrorPairs[mirrorPairCount];
extern const BracketPair bracketPairs[bracketPairCount];
} // namespace BidiTable

BidiClass bidiClassOf(char32_t codepoint);

// The codepoint itself when it has no mirror.
char32_t bidiMirroredGlyph(char32_t codepoint);

const BidiTable::BracketPair* bidiBracketOf(char32_t codepoint);

// The canonical equivalent BD16 compares brackets by.
char32_t bidiCanonicalBracket(char32_t codepoint);
} // namespace eacp::Text
