#pragma once

#include <cstdint>

namespace eacp::Text
{
// The three Unicode tables the bidirectional algorithm (UAX #9) reads,
// generated from the Unicode 16.0 character database: Bidi_Class from
// extracted/DerivedBidiClass.txt (UnicodeData.txt field 4 plus the @missing
// defaults that give unassigned codepoints in right-to-left blocks R or AL
// rather than L), Bidi_Paired_Bracket and its type from BidiBrackets.txt, and
// Bidi_Mirroring_Glyph from BidiMirroring.txt. All three are sorted, merged,
// inclusive ranges searched by binary search, the shape UnicodeEmoji.h uses.
// The data lives in UnicodeBidiTables.cpp.

// The Bidi_Class property values, named as UAX #9 abbreviates them: the
// strong and weak types, the neutrals, and the explicit formatting characters
// - embeddings and overrides, which X9 removes, and isolates, which it keeps.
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

// Everything the table does not name is L, which is both the property's
// default and by far its commonest value, so only the rest is here.
extern const ClassRange classRanges[classRangeCount];
extern const MirrorPair mirrorPairs[mirrorPairCount];
extern const BracketPair bracketPairs[bracketPairCount];
} // namespace BidiTable

BidiClass bidiClassOf(char32_t codepoint);

// The Bidi_Mirroring_Glyph, or the codepoint itself where there is none,
// which is what rule L4 wants: it mirrors only what has a mirror.
char32_t bidiMirroredGlyph(char32_t codepoint);

const BidiTable::BracketPair* bidiBracketOf(char32_t codepoint);

// BD16 compares brackets under canonical equivalence, and the only pair that
// matters for is the angle brackets Unicode deprecated for the CJK ones.
char32_t bidiCanonicalBracket(char32_t codepoint);
} // namespace eacp::Text
