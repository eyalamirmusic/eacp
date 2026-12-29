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
    "groups",
    "groupWidth",
    "kernel",
    "run",
    "thread",
    "threads",
    "std",
    "threadLanes",
    "eacp",
    "esimd",
    "main",
};

constexpr std::string_view supportNames[] = {
    "applyAtomic",
    "areConsecutiveFrom",
    "assign",
    "atomicAdd",
    "atomicAnd",
    "atomicExchange",
    "atomicLoad",
    "atomicOr",
    "atomicStore",
    "atomicSub",
    "atomicXor",
    "bitsOf",
    "clamp",
    "faceForward",
    "forEachActiveLane",
    "forEachAtomic",
    "forEachBlock",
    "forEachCoveringRegister",
    "forEachRegister",
    "floatsOf",
    "fract",
    "fromBits",
    "fromFloatBits",
    "fusedMultiplyAdd",
    "gatherActive",
    "gatherComponent",
    "gatherFourActive",
    "gatherLanes",
    "gatherThreeActive",
    "gatherTwoActive",
    "holdsAllLanes",
    "holdsFourAtEachLane",
    "inverseSqrt",
    "laneCount",
    "leadingLanes",
    "lesser",
    "loadEachLane",
    "loadLanes",
    "reflect",
    "refract",
    "roundHalfAway",
    "roundUpToRegisters",
    "scatterActive",
    "scatterComponents",
    "scatterVector",
    "select",
    "sign",
    "smoothstep",
    "squaredDifference",
    "step",
    "storeActive",
    "storeEachLane",
    "storeLanes",
    "takeThreadRow",
    "uniformDivisor",
    "uniformFloat",
    "uniformInt",
    "uniformUInt",
    "uniformWord",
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
