#pragma once

#include "Containers.h"

#include <concepts>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>

namespace eacp::Strings
{
// Strips leading and trailing spaces, tabs, CRs and LFs.
std::string trim(std::string_view s);

// The last line holding anything but whitespace, its trailing whitespace and
// line ending stripped; empty when there is none.
std::string lastNonEmptyLine(std::string_view text);
// The whole line, without its line ending, holding the first occurrence of
// needle; empty when needle is absent. An empty needle matches the first line.
std::string lineContaining(std::string_view text, std::string_view needle);

// ASCII-only lowercasing, for matching extensions, header names and the like.
std::string toLower(std::string_view s);
std::string toUpper(std::string_view s);

// Changes the case of the first character only, leaving the rest as written -
// for identifiers and labels, where lowercasing the whole string would destroy
// casing that is already meaningful ("Escape", not "ESCAPE"). Empty in, empty
// out.
std::string capitalize(std::string_view s);
std::string uncapitalize(std::string_view s);

bool equalsCaseInsensitive(std::string_view a, std::string_view b);

// The pieces between each delimiter, empty ones included. With maximumParts
// above zero the last piece is the unsplit rest, so "a b c" split on ' ' into
// two is {"a", "b c"}.
Vector<std::string>
    split(std::string_view text, char delimiter, int maximumParts = 0);

// The parts with separator between each, empty parts included.
std::string join(const Vector<std::string>& parts, std::string_view separator);

// Locale-independent; a byte above 0x7F, so any negative char, is false.
bool isAsciiDigit(char c);
bool isAsciiLetter(char c);
bool isAsciiAlphanumeric(char c);

int hexCharToInt(char c);

// A hexadecimal number, with or without a leading "0x" or "0X", the whole of
// text: nullopt for empty text, any other character, or a value past 64 bits.
std::optional<std::uint64_t> parseHex(std::string_view text);

// Two lowercase hex digits per byte, in order: {0x0a, 0xff} is "0aff".
std::string toHex(Span<const std::uint8_t> bytes);

// Two lowercase hex digits per byte of T, zero padded, no "0x". A signed value
// writes its bit pattern, so the HRESULT -2147024891 is "80070005".
std::string formatHex(std::uint8_t value);
std::string formatHex(std::uint16_t value);
std::string formatHex(std::uint32_t value);
std::string formatHex(std::uint64_t value);

template <std::integral T>
std::string formatHex(T value)
{
    if constexpr (sizeof(T) == sizeof(std::uint8_t))
        return formatHex(static_cast<std::uint8_t>(value));
    else if constexpr (sizeof(T) == sizeof(std::uint16_t))
        return formatHex(static_cast<std::uint16_t>(value));
    else if constexpr (sizeof(T) == sizeof(std::uint32_t))
        return formatHex(static_cast<std::uint32_t>(value));
    else
    {
        static_assert(sizeof(T) == sizeof(std::uint64_t));
        return formatHex(static_cast<std::uint64_t>(value));
    }
}

// UTF-8 -> the platform's wide encoding: UTF-16 where wchar_t is 16 bits
// (Windows), UTF-32 where it is 32 (Linux, macOS). This is the single place the
// framework crosses that boundary - every Win32 -W call, Media Foundation URL
// and DirectWrite string goes through here.
//
// Hand-rolled rather than MultiByteToWideChar so one implementation serves every
// platform, and so the answer never depends on a code page or a locale.
//
// Malformed input is not an error: each ill-formed byte becomes U+FFFD and the
// scan resumes at the next one, so this neither throws nor fails. Callers that
// must reject bad UTF-8 have to check before converting.
std::wstring widen(std::string_view utf8);

// The reverse leg, on the same contract: unpaired surrogates and units past
// U+10FFFF become U+FFFD, so it neither throws nor fails. Together these two are
// the framework's only UTF-8 conversions - nothing else should call
// MultiByteToWideChar or WideCharToMultiByte for them. The one other conversion
// is App/CommandLine-Windows.cpp's to the ANSI code page, which reproduces what
// the C runtime handed main() and is never used as text.
std::string narrow(std::wstring_view wide);

// Number/bool → string. String-like and char inputs pass through unchanged so
// callers can concatenate heterogeneous values without minding their types.
// This is the single place the framework turns a value into text (see LOG).
std::string toString(const std::string& s);
std::string toString(std::string_view s);
std::string toString(const char* s);
std::string toString(char* s);
std::string toString(char c);
std::string toString(bool b);

template <typename T>
std::string toString(const T& value)
{
    if constexpr (std::is_enum_v<T>)
        return std::to_string(static_cast<std::underlying_type_t<T>>(value));
    else
    {
        static_assert(std::is_arithmetic_v<T>,
                      "toString handles strings, bool, char, enums and numbers");
        return std::to_string(value);
    }
}

// Concatenates any mix of the above into one string, left to right.
template <typename... Args>
std::string concat(const Args&... args)
{
    return (std::string {} + ... + toString(args));
}

namespace Detail
{
// The floating half of tryParse, out of line because floating from_chars is
// not available on every target eacp supports (Apple's libc++ has it only from
// macOS 26). It reads through strtod/strtof under the C locale and holds them
// to from_chars' grammar: an optional '-', no '+', no leading whitespace, no
// hex, and the whole input consumed. A value too large for the type fails;
// one too small rounds towards zero.
bool parseFloating(std::string_view s, float& out);
bool parseFloating(std::string_view s, double& out);

// The integer half: std::from_chars, base 10, the whole input consumed.
bool parseInteger(std::string_view s, char& out);
bool parseInteger(std::string_view s, signed char& out);
bool parseInteger(std::string_view s, unsigned char& out);
bool parseInteger(std::string_view s, short& out);
bool parseInteger(std::string_view s, unsigned short& out);
bool parseInteger(std::string_view s, int& out);
bool parseInteger(std::string_view s, unsigned int& out);
bool parseInteger(std::string_view s, long& out);
bool parseInteger(std::string_view s, unsigned long& out);
bool parseInteger(std::string_view s, long long& out);
bool parseInteger(std::string_view s, unsigned long long& out);
} // namespace Detail

// string → number, the counterpart to toString. Integers go through from_chars
// (Detail::parseInteger) and float/double through Detail::parseFloating, so
// neither throws nor depends on the locale, and both reject trailing junk.
// Returns nullopt unless the whole string is a valid T.
template <typename T>
std::optional<T> tryParse(std::string_view s)
{
    static_assert((std::is_integral_v<T> && !std::is_same_v<T, bool>)
                      || std::is_same_v<T, float> || std::is_same_v<T, double>,
                  "tryParse<T> handles integers, float and double; use "
                  "tryParseBool for bool");
    auto value = T {};

    if constexpr (std::is_floating_point_v<T>)
    {
        if (!Detail::parseFloating(s, value))
            return std::nullopt;
    }
    else
    {
        if (!Detail::parseInteger(s, value))
            return std::nullopt;
    }

    return value;
}

// true/yes/on/1 and false/no/off/0, in any case. Nothing else, not even
// surrounding whitespace.
std::optional<bool> tryParseBool(std::string_view s);

template <typename T>
T parseOr(std::string_view s, T fallback)
{
    return tryParse<T>(s).value_or(fallback);
}

std::optional<float> tryParseFloat(const std::string& s);
std::optional<int> tryParseInt(const std::string& s);

float parseFloatOr(const std::string& s, float fallback = 0.f);
int parseIntOr(const std::string& s, int fallback = 0);
} // namespace eacp::Strings
