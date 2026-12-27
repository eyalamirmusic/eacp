#include "NativeNames.h"

#include <eacp/Core/Utils/Strings.h>

#include <algorithm>

namespace eacp::GPU::CpuCompute
{
namespace
{
constexpr std::string_view generatedFunctionNames[] = {
    "active",
    "activeLanes",
    "dispatch",
    "firstThread",
    "groups",
    "groupWidth",
    "kernel",
    "lane",
    "run",
    "thread",
    "threadCount",
    "threads",
    "std",
    "threadLanes",
    "eacp",
    "esimd",
    "main",
};

constexpr std::string_view supportNames[] = {
    "activeLanesAt",
    "allOf",
    "anyOf",
    "applyAt",
    "applyAtomic",
    "applyEach",
    "arcCosineOf",
    "arcSineOf",
    "arcTangentOf",
    "arcTangentOfRatio",
    "areaCosineOf",
    "areaSineOf",
    "areaTangentOf",
    "areConsecutiveFrom",
    "areDifferent",
    "areEqual",
    "asSigned",
    "assign",
    "asUnsigned",
    "atomicAdd",
    "atomicAnd",
    "atomicExchange",
    "atomicLoad",
    "atomicOr",
    "atomicStore",
    "atomicSub",
    "atomicXor",
    "binaryLogarithmOf",
    "bitFieldOf",
    "bitsOf",
    "blockLanes",
    "clampBetween",
    "columnAt",
    "complementaryErrorFunctionOf",
    "componentOf",
    "cosineOf",
    "countLeadingZeros",
    "countOneBits",
    "countTrailingZeros",
    "crossProduct",
    "decimalLogarithmOf",
    "determinantOf",
    "directionOf",
    "distanceBetween",
    "dotProduct",
    "errorFunctionOf",
    "exponentialOf",
    "firstTrailingBit",
    "floatBitsOf",
    "floatsOf",
    "foldComponents",
    "forEachActiveLane",
    "forEachAtomic",
    "forEachBlock",
    "forEachRegister",
    "fractionOf",
    "fromBits",
    "fromFloatBits",
    "fuseMultiplyAdd",
    "gatherActive",
    "gatherComponent",
    "gatherFourActive",
    "gatherLanes",
    "gatherThreeActive",
    "gatherTwoActive",
    "holdsAllLanes",
    "holdsFourAtEachLane",
    "hyperbolicCosineOf",
    "hyperbolicSineOf",
    "hyperbolicTangentOf",
    "insertBits",
    "inverseSqrt",
    "laneCount",
    "lanesOf",
    "leadingBitOf",
    "leadingLanes",
    "lengthOf",
    "loadEachLane",
    "loadLanes",
    "logarithmOf",
    "mapEachLane",
    "mapEachWord",
    "mapRow",
    "matrixTimesMatrix",
    "matrixTimesVector",
    "mix",
    "negateWhere",
    "packBFloat16x2",
    "packEachLane",
    "packHalf2",
    "packInt8x4",
    "packSnorm16x2",
    "packSnorm8x4",
    "packUInt8x4",
    "packUnorm16x2",
    "packUnorm8x4",
    "powerOf",
    "powerOfTwo",
    "readBFloat16",
    "readHalf",
    "readInt8",
    "readUInt8",
    "reflectAbout",
    "refractThrough",
    "registerCountOf",
    "reverseBits",
    "roundedToHalf",
    "roundHalfAway",
    "rowOf",
    "scatterActive",
    "scatterVector",
    "select",
    "signedQuotient",
    "signedRemainder",
    "signedUniformDivisor",
    "signOf",
    "sineOf",
    "smoothBetween",
    "stepAt",
    "storeActive",
    "storeEachLane",
    "storeLanes",
    "takeThreadRow",
    "tangentOf",
    "toFloat",
    "toSigned",
    "toUnsigned",
    "transposeOf",
    "turnAgainst",
    "uniformDivisor",
    "uniformFloat",
    "uniformInt",
    "uniformLanes",
    "uniformUInt",
    "uniformWord",
    "unpackBFloat16x2",
    "unpackEachLane",
    "unpackHalf2",
    "unpackInt4x4",
    "unpackInt8x4",
    "unpackSnorm16x2",
    "unpackSnorm8x4",
    "unpackUInt4x4",
    "unpackUInt8x4",
    "unpackUnorm16x2",
    "unpackUnorm8x4",
    "unsignedQuotient",
    "unsignedRemainder",
    "vectorTimesMatrix",
    "widthOf",
    "zipRows",
};

constexpr std::string_view keywords[] = {
    "alignas",   "alignof",  "and",      "asm",      "auto",      "bitand",
    "bitor",     "bool",     "break",    "case",     "catch",     "char",
    "class",     "compl",    "concept",  "const",    "consteval", "constexpr",
    "constinit", "continue", "decltype", "default",  "delete",    "do",
    "double",    "else",     "enum",     "explicit", "export",    "extern",
    "false",     "float",    "for",      "friend",   "goto",      "if",
    "inline",    "int",      "long",     "mutable",  "namespace", "new",
    "noexcept",  "not",      "nullptr",  "operator", "or",        "private",
    "protected", "public",   "register", "requires", "return",    "short",
    "signed",    "sizeof",   "static",   "struct",   "switch",    "template",
    "this",      "throw",    "true",     "try",      "typedef",   "typeid",
    "typename",  "union",    "unsigned", "using",    "virtual",   "void",
    "volatile",  "while",    "xor",
};

template <typename Names>
bool isIn(const Names& names, std::string_view name)
{
    return std::ranges::find(names, name) != std::ranges::end(names);
}

bool isReserved(std::string_view name)
{
    return isIn(generatedFunctionNames, name) || isIn(supportNames, name)
           || isIn(keywords, name);
}

std::string toCamelCase(std::string_view text)
{
    auto identifier = std::string {};
    auto startsWord = false;

    for (auto character: text)
    {
        if (!Strings::isAsciiAlphanumeric(character))
        {
            startsWord = !identifier.empty();
            continue;
        }

        identifier += startsWord ? Strings::toUpperAscii(character) : character;
        startsWord = false;
    }

    return Strings::uncapitalize(identifier);
}

std::string toIdentifier(std::string_view text)
{
    auto identifier = toCamelCase(text);

    if (identifier.empty() || Strings::isAsciiDigit(identifier.front()))
        identifier.insert(0, "value");

    if (identifier.size() > static_cast<std::size_t>(NativeNames::maxLength))
        identifier.resize(static_cast<std::size_t>(NativeNames::maxLength));

    return identifier;
}
} // namespace

std::string NativeNames::claim(std::string_view wanted)
{
    auto base = toIdentifier(wanted);
    auto name = base;

    for (auto number = 2; isTaken(name); ++number)
        name = base + std::to_string(number);

    claimed.add(name);
    return name;
}

bool NativeNames::isTaken(std::string_view name) const
{
    return isReserved(name) || isIn(claimed, name);
}
} // namespace eacp::GPU::CpuCompute
