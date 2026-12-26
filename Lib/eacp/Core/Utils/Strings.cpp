#include "Strings.h"

#include <ESIMD/Ops.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <clocale>
#include <cmath>
#include <cstdlib>
#include <limits>

#if defined(__APPLE__)
#include <xlocale.h>
#elif !defined(_WIN32) && !defined(__ANDROID__)
#include <locale.h>
#endif

namespace eacp::Strings
{
namespace
{
constexpr auto hexPrefixes = Array<std::string_view, 2> {"0x", "0X"};
constexpr auto hexBase = 16;
constexpr auto maxCodepoint = char32_t {0x10FFFF};
constexpr auto firstAstral = char32_t {0x10000};
constexpr auto asciiCaseOffset = 'a' - 'A';

bool isLeadSurrogate(char32_t unit)
{
    return unit >= 0xD800 && unit <= 0xDBFF;
}

bool isTrailSurrogate(char32_t unit)
{
    return unit >= 0xDC00 && unit <= 0xDFFF;
}

bool isSurrogate(char32_t unit)
{
    return isLeadSurrogate(unit) || isTrailSurrogate(unit);
}

bool isScalarValue(char32_t codepoint)
{
    return codepoint <= maxCodepoint && !isSurrogate(codepoint);
}

struct Utf8Lead
{
    int continuations = -1;
    unsigned char lowest = 0x80;
    unsigned char highest = 0xBF;
    char32_t bits = 0;
};

// Table 3-7 of the Unicode standard.
Utf8Lead utf8Lead(unsigned char lead)
{
    if (lead < 0x80)
        return {0, 0, 0, lead};
    if (lead < 0xC2)
        return {};
    if (lead < 0xE0)
        return {1, 0x80, 0xBF, char32_t(lead & 0x1F)};
    if (lead == 0xE0)
        return {2, 0xA0, 0xBF, char32_t(lead & 0x0F)};
    if (lead == 0xED)
        return {2, 0x80, 0x9F, char32_t(lead & 0x0F)};
    if (lead < 0xF0)
        return {2, 0x80, 0xBF, char32_t(lead & 0x0F)};
    if (lead == 0xF0)
        return {3, 0x90, 0xBF, char32_t(lead & 0x07)};
    if (lead < 0xF4)
        return {3, 0x80, 0xBF, char32_t(lead & 0x07)};
    if (lead == 0xF4)
        return {3, 0x80, 0x8F, char32_t(lead & 0x07)};
    return {};
}

struct Utf8Step
{
    char32_t codepoint = replacementCharacter;
    std::size_t length = 1;
    bool valid = false;
};

Utf8Step decodeUtf8Step(std::string_view text, std::size_t index)
{
    const auto lead = utf8Lead(static_cast<unsigned char>(text[index]));

    if (lead.continuations < 0)
        return {};

    auto step = Utf8Step {lead.bits, 1, true};

    for (auto k = 0; k < lead.continuations; ++k)
    {
        const auto at = index + step.length;

        if (at >= text.size())
            return {replacementCharacter, step.length, false};

        const auto byte = static_cast<unsigned char>(text[at]);
        const auto lowest = k == 0 ? lead.lowest : (unsigned char) 0x80;
        const auto highest = k == 0 ? lead.highest : (unsigned char) 0xBF;

        if (byte < lowest || byte > highest)
            return {replacementCharacter, step.length, false};

        step.codepoint = (step.codepoint << 6) | (byte & 0x3F);
        ++step.length;
    }

    return step;
}

bool isLongAscii(std::string_view text)
{
    constexpr auto shortestWorthScanning = std::size_t {64};
    constexpr auto longestScannable = std::size_t {std::numeric_limits<int>::max()};
    static constexpr auto asciiBytes = esimd::below(0x80);

    return text.size() >= shortestWorthScanning && text.size() <= longestScannable
           && esimd::allOf(text, asciiBytes);
}

std::size_t validUtf8End(std::string_view text, std::size_t index)
{
    while (index < text.size())
    {
        const auto step = decodeUtf8Step(text, index);

        if (!step.valid)
            break;

        index += step.length;
    }

    return index;
}

template <typename Unit>
void appendUtf16Units(std::basic_string<Unit>& out, char32_t codepoint)
{
    if (!isScalarValue(codepoint))
        codepoint = replacementCharacter;

    if (codepoint >= firstAstral)
    {
        const auto offset = codepoint - firstAstral;
        out += static_cast<Unit>(0xD800 + (offset >> 10));
        out += static_cast<Unit>(0xDC00 + (offset & 0x3FF));
        return;
    }

    out += static_cast<Unit>(codepoint);
}

template <typename Unit>
char32_t decodeUtf16At(std::basic_string_view<Unit> text, std::size_t& index)
{
    auto unitAt = [&](std::size_t at)
    {
        return static_cast<char32_t>(
            static_cast<std::make_unsigned_t<Unit>>(text[at]));
    };

    const auto unit = unitAt(index++);

    if (isLeadSurrogate(unit) && index < text.size()
        && isTrailSurrogate(unitAt(index)))
    {
        const auto trail = unitAt(index++);
        return firstAstral + ((unit - 0xD800) << 10) + (trail - 0xDC00);
    }

    return isSurrogate(unit) ? replacementCharacter : unit;
}

template <typename Unit>
std::string utf8FromUtf16(std::basic_string_view<Unit> utf16)
{
    auto out = std::string {};
    out.reserve(utf16.size());

    for (auto index = std::size_t {0}; index < utf16.size();)
        appendUtf8(out, decodeUtf16At(utf16, index));

    return out;
}
} // namespace

bool isUtf8Continuation(char c)
{
    return (static_cast<unsigned char>(c) & 0xC0) == 0x80;
}

char32_t decodeUtf8(std::string_view text, std::size_t& index)
{
    if (index >= text.size())
    {
        index = text.size();
        return replacementCharacter;
    }

    const auto step = decodeUtf8Step(text, index);
    index += step.length;
    return step.codepoint;
}

void appendUtf8(std::string& out, char32_t codepoint)
{
    if (!isScalarValue(codepoint))
        codepoint = replacementCharacter;

    if (codepoint < 0x80)
    {
        out += static_cast<char>(codepoint);
    }
    else if (codepoint < 0x800)
    {
        out += static_cast<char>(0xC0 | (codepoint >> 6));
        out += static_cast<char>(0x80 | (codepoint & 0x3F));
    }
    else if (codepoint < firstAstral)
    {
        out += static_cast<char>(0xE0 | (codepoint >> 12));
        out += static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (codepoint & 0x3F));
    }
    else
    {
        out += static_cast<char>(0xF0 | (codepoint >> 18));
        out += static_cast<char>(0x80 | ((codepoint >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (codepoint & 0x3F));
    }
}

bool isValidUtf8(std::string_view text)
{
    return isLongAscii(text) || validUtf8End(text, 0) == text.size();
}

std::string sanitizeUtf8(std::string_view text)
{
    if (isLongAscii(text))
        return std::string {text};

    auto out = std::string {};
    out.reserve(text.size());

    auto index = std::size_t {0};

    while (true)
    {
        const auto validEnd = validUtf8End(text, index);
        out.append(text.substr(index, validEnd - index));

        if (validEnd == text.size())
            return out;

        appendUtf8(out, replacementCharacter);
        index = validEnd + decodeUtf8Step(text, validEnd).length;
    }
}

std::string_view truncateUtf8(std::string_view text, std::size_t maxBytes)
{
    if (text.size() <= maxBytes)
        return text;

    constexpr auto longestContinuationRun = 3;
    auto start = maxBytes;

    for (auto back = 0; back < longestContinuationRun && start > 0
                        && isUtf8Continuation(text[start]);
         ++back)
        --start;

    if (start < maxBytes && start + decodeUtf8Step(text, start).length > maxBytes)
        return text.substr(0, start);

    return text.substr(0, maxBytes);
}

std::u16string toUtf16(std::string_view utf8)
{
    auto out = std::u16string {};
    out.reserve(utf8.size());

    for (auto index = std::size_t {0}; index < utf8.size();)
        appendUtf16Units(out, decodeUtf8(utf8, index));

    return out;
}

void appendUtf16(std::u16string& out, char32_t codepoint)
{
    appendUtf16Units(out, codepoint);
}

char32_t decodeUtf16(std::u16string_view text, std::size_t& index)
{
    if (index >= text.size())
    {
        index = text.size();
        return replacementCharacter;
    }

    return decodeUtf16At(text, index);
}

std::string toUtf8(std::u16string_view utf16)
{
    return utf8FromUtf16(utf16);
}

std::wstring widen(std::string_view utf8)
{
    auto out = std::wstring {};
    out.reserve(utf8.size());

    for (auto index = std::size_t {0}; index < utf8.size();)
    {
        const auto codepoint = decodeUtf8(utf8, index);

        if constexpr (sizeof(wchar_t) == 2)
            appendUtf16Units(out, codepoint);
        else
            out += static_cast<wchar_t>(codepoint);
    }

    return out;
}

std::string narrow(std::wstring_view wide)
{
    if constexpr (sizeof(wchar_t) == 2)
    {
        return utf8FromUtf16(wide);
    }
    else
    {
        auto out = std::string {};
        out.reserve(wide.size());

        for (auto unit: wide)
            appendUtf8(out, static_cast<char32_t>(unit));

        return out;
    }
}

std::string toString(const std::string& s)
{
    return s;
}

std::string toString(std::string_view s)
{
    return std::string {s};
}

std::string toString(const char* s)
{
    return std::string {s};
}

std::string toString(char* s)
{
    return std::string {s};
}

std::string toString(char c)
{
    return std::string(1, c);
}

std::string toString(bool b)
{
    return b ? "true" : "false";
}

std::string_view trimmedView(std::string_view s)
{
    const auto first = std::find_if_not(s.begin(), s.end(), isAsciiSpace);
    const auto last = std::find_if_not(s.rbegin(), s.rend(), isAsciiSpace).base();

    if (first >= last)
        return {};

    return s.substr(static_cast<std::size_t>(first - s.begin()),
                    static_cast<std::size_t>(last - first));
}

std::string_view trimmedView(std::string_view s, std::string_view characters)
{
    const auto begin = s.find_first_not_of(characters);

    if (begin == std::string_view::npos)
        return {};

    const auto end = s.find_last_not_of(characters);
    return s.substr(begin, end - begin + 1);
}

std::string trim(std::string_view s)
{
    return std::string {trimmedView(s)};
}

std::string_view nextLine(std::string_view& rest)
{
    const auto end = rest.find('\n');
    auto line = rest.substr(0, end);

    rest =
        end == std::string_view::npos ? std::string_view {} : rest.substr(end + 1);

    if (!line.empty() && line.back() == '\r')
        line.remove_suffix(1);

    return line;
}

namespace
{
std::string_view::size_type lineStart(std::string_view text,
                                      std::string_view::size_type position)
{
    if (position == 0)
        return 0;

    auto previousBreak = text.find_last_of("\r\n", position - 1);
    return previousBreak == std::string_view::npos ? 0 : previousBreak + 1;
}
} // namespace

std::string lastNonEmptyLine(std::string_view text)
{
    auto end = text.find_last_not_of("\r\n \t");

    if (end == std::string_view::npos)
        return {};

    auto first = lineStart(text, end);
    return std::string {text.substr(first, end + 1 - first)};
}

std::string lineContaining(std::string_view text, std::string_view needle)
{
    auto found = text.find(needle);

    if (found == std::string_view::npos)
        return {};

    auto first = lineStart(text, found);
    auto last = text.find_first_of("\r\n", found);
    auto length = last == std::string_view::npos ? last : last - first;
    return std::string {text.substr(first, length)};
}

char toLowerAscii(char c)
{
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c + asciiCaseOffset) : c;
}

char toUpperAscii(char c)
{
    return c >= 'a' && c <= 'z' ? static_cast<char>(c - asciiCaseOffset) : c;
}

std::string toLower(std::string_view s)
{
    auto result = std::string {s};
    std::transform(result.begin(), result.end(), result.begin(), toLowerAscii);
    return result;
}

std::string toUpper(std::string_view s)
{
    auto result = std::string {s};
    std::transform(result.begin(), result.end(), result.begin(), toUpperAscii);
    return result;
}

std::string capitalize(std::string_view s)
{
    auto result = std::string {s};

    if (!result.empty())
        result[0] = toUpperAscii(result[0]);

    return result;
}

std::string uncapitalize(std::string_view s)
{
    auto result = std::string {s};

    if (!result.empty())
        result[0] = toLowerAscii(result[0]);

    return result;
}

bool equalsCaseInsensitive(std::string_view a, std::string_view b)
{
    return std::equal(a.begin(),
                      a.end(),
                      b.begin(),
                      b.end(),
                      [](char x, char y)
                      { return toLowerAscii(x) == toLowerAscii(y); });
}

bool startsWithCaseInsensitive(std::string_view text, std::string_view prefix)
{
    return text.size() >= prefix.size()
           && equalsCaseInsensitive(text.substr(0, prefix.size()), prefix);
}

bool endsWithCaseInsensitive(std::string_view text, std::string_view suffix)
{
    return text.size() >= suffix.size()
           && equalsCaseInsensitive(text.substr(text.size() - suffix.size()),
                                    suffix);
}

bool contains(std::string_view text, std::string_view part)
{
    return text.find(part) != std::string_view::npos;
}

int countOccurrences(std::string_view text, std::string_view part)
{
    if (part.empty())
        return 0;

    auto found = 0;

    for (auto at = text.find(part); at != std::string_view::npos;
         at = text.find(part, at + part.size()))
        ++found;

    return found;
}

Span<const std::uint8_t> asBytes(std::string_view text)
{
    return {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
}

Vector<std::string> split(std::string_view text, char delimiter, int maximumParts)
{
    auto parts = Vector<std::string> {};

    while (maximumParts <= 0 || parts.size() + 1 < maximumParts)
    {
        const auto end = text.find(delimiter);

        if (end == std::string_view::npos)
            break;

        parts.emplace_back(text.substr(0, end));
        text.remove_prefix(end + 1);
    }

    parts.emplace_back(text);
    return parts;
}

std::string join(const Vector<std::string>& parts, std::string_view separator)
{
    auto joined = std::string {};

    for (auto index = 0; index < parts.size(); ++index)
    {
        if (index > 0)
            joined += separator;

        joined += parts[index];
    }

    return joined;
}

bool isAsciiDigit(char c)
{
    return c >= '0' && c <= '9';
}

bool isAsciiLetter(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

bool isAsciiAlphanumeric(char c)
{
    return isAsciiLetter(c) || isAsciiDigit(c);
}

bool isAsciiSpace(char c)
{
    return c == ' ' || (c >= '\t' && c <= '\r');
}

int hexCharToInt(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

std::optional<std::uint64_t> parseHex(std::string_view text)
{
    for (const auto prefix: hexPrefixes)
    {
        if (text.starts_with(prefix))
        {
            text.remove_prefix(prefix.size());
            break;
        }
    }

    auto value = std::uint64_t {0};
    const auto* last = text.data() + text.size();
    const auto [stop, error] = std::from_chars(text.data(), last, value, hexBase);

    if (text.empty() || error != std::errc {} || stop != last)
        return std::nullopt;

    return value;
}

std::string toHex(Span<const std::uint8_t> bytes)
{
    constexpr auto hexDigits = std::string_view {"0123456789abcdef"};
    constexpr auto nibbleBits = 4;
    constexpr auto nibbleMask = 0xf;

    auto hex = std::string {};
    hex.reserve(bytes.getSize() * 2);

    for (auto byte: bytes)
    {
        hex.push_back(hexDigits[byte >> nibbleBits]);
        hex.push_back(hexDigits[byte & nibbleMask]);
    }

    return hex;
}

std::string percentDecode(std::string_view encoded)
{
    constexpr auto nibbleBits = 4;

    auto out = std::string {};
    out.reserve(encoded.size());

    for (auto i = std::size_t {0}; i < encoded.size(); ++i)
    {
        if (encoded[i] == '%' && i + 2 < encoded.size())
        {
            const auto high = hexCharToInt(encoded[i + 1]);
            const auto low = hexCharToInt(encoded[i + 2]);

            if (high >= 0 && low >= 0)
            {
                out.push_back(static_cast<char>((high << nibbleBits) | low));
                i += 2;
                continue;
            }
        }

        out.push_back(encoded[i]);
    }

    return out;
}

std::optional<float> tryParseFloat(std::string_view s)
{
    return tryParse<float>(s);
}

std::optional<int> tryParseInt(std::string_view s)
{
    return tryParse<int>(s);
}

std::optional<std::int64_t> tryParseWholeNumber(std::string_view text, int base)
{
    constexpr auto largest =
        static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());

    auto value = std::uint64_t {0};
    const auto* last = text.data() + text.size();
    const auto [stop, error] = std::from_chars(text.data(), last, value, base);

    if (text.empty() || error != std::errc {} || stop != last || value > largest)
        return std::nullopt;

    return static_cast<std::int64_t>(value);
}

namespace
{
bool startsWithHexPrefix(std::string_view s)
{
    return s.size() >= 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X');
}

bool looksLikeAFromCharsNumber(std::string_view s)
{
    auto body = !s.empty() && s.front() == '-' ? s.substr(1) : s;

    if (body.empty() || startsWithHexPrefix(body))
        return false;

    auto first = body.front();
    auto lower = toLowerAscii(first);

    return isAsciiDigit(first) || first == '.' || lower == 'i' || lower == 'n';
}

#if defined(_WIN32)
_locale_t cLocale()
{
    static auto locale = _create_locale(LC_ALL, "C");
    return locale;
}

float readFloating(const char* text, char** end, float*)
{
    return _strtof_l(text, end, cLocale());
}

double readFloating(const char* text, char** end, double*)
{
    return _strtod_l(text, end, cLocale());
}
#elif defined(__ANDROID__)
float readFloating(const char* text, char** end, float*)
{
    return std::strtof(text, end);
}

double readFloating(const char* text, char** end, double*)
{
    return std::strtod(text, end);
}
#else
locale_t cLocale()
{
    static auto locale = newlocale(LC_ALL_MASK, "C", locale_t {});
    return locale;
}

float readFloating(const char* text, char** end, float*)
{
    return strtof_l(text, end, cLocale());
}

double readFloating(const char* text, char** end, double*)
{
    return strtod_l(text, end, cLocale());
}
#endif

template <typename T>
bool parseFloatingAs(std::string_view s, T& out)
{
    if (!looksLikeAFromCharsNumber(s))
        return false;

    auto text = std::string {s};
    auto* end = static_cast<char*>(nullptr);

    errno = 0;
    auto value = readFloating(text.c_str(), &end, static_cast<T*>(nullptr));

    if (end != text.c_str() + text.size())
        return false;

    if (errno == ERANGE && std::isinf(value))
        return false;

    out = value;
    return true;
}
} // namespace

bool Detail::parseFloating(std::string_view s, float& out)
{
    return parseFloatingAs(s, out);
}

bool Detail::parseFloating(std::string_view s, double& out)
{
    return parseFloatingAs(s, out);
}

template <typename T>
static bool parseIntegerAs(std::string_view s, T& out)
{
    auto* last = s.data() + s.size();
    auto [ptr, ec] = std::from_chars(s.data(), last, out);
    return ec == std::errc {} && ptr == last;
}

bool Detail::parseInteger(std::string_view s, char& out)
{
    return parseIntegerAs(s, out);
}

bool Detail::parseInteger(std::string_view s, signed char& out)
{
    return parseIntegerAs(s, out);
}

bool Detail::parseInteger(std::string_view s, unsigned char& out)
{
    return parseIntegerAs(s, out);
}

bool Detail::parseInteger(std::string_view s, short& out)
{
    return parseIntegerAs(s, out);
}

bool Detail::parseInteger(std::string_view s, unsigned short& out)
{
    return parseIntegerAs(s, out);
}

bool Detail::parseInteger(std::string_view s, int& out)
{
    return parseIntegerAs(s, out);
}

bool Detail::parseInteger(std::string_view s, unsigned int& out)
{
    return parseIntegerAs(s, out);
}

bool Detail::parseInteger(std::string_view s, long& out)
{
    return parseIntegerAs(s, out);
}

bool Detail::parseInteger(std::string_view s, unsigned long& out)
{
    return parseIntegerAs(s, out);
}

bool Detail::parseInteger(std::string_view s, long long& out)
{
    return parseIntegerAs(s, out);
}

bool Detail::parseInteger(std::string_view s, unsigned long long& out)
{
    return parseIntegerAs(s, out);
}

template <typename T>
static std::string formatHexAs(T value)
{
    constexpr auto hexDigitsPerByte = std::size_t {2};
    constexpr auto width = sizeof(T) * hexDigitsPerByte;

    auto digits = std::array<char, width> {};
    const auto end =
        std::to_chars(digits.data(), digits.data() + width, value, hexBase).ptr;
    const auto digitCount = static_cast<std::size_t>(end - digits.data());

    auto text = std::string(width - digitCount, '0');
    text.append(digits.data(), digitCount);
    return text;
}

std::string formatHex(std::uint8_t value)
{
    return formatHexAs(value);
}

std::string formatHex(std::uint16_t value)
{
    return formatHexAs(value);
}

std::string formatHex(std::uint32_t value)
{
    return formatHexAs(value);
}

std::string formatHex(std::uint64_t value)
{
    return formatHexAs(value);
}

std::optional<bool> tryParseBool(std::string_view s)
{
    for (auto word: {"true", "yes", "on", "1"})
        if (equalsCaseInsensitive(s, word))
            return true;

    for (auto word: {"false", "no", "off", "0"})
        if (equalsCaseInsensitive(s, word))
            return false;

    return std::nullopt;
}

float parseFloatOr(std::string_view s, float fallback)
{
    return tryParseFloat(s).value_or(fallback);
}

int parseIntOr(std::string_view s, int fallback)
{
    return tryParseInt(s).value_or(fallback);
}
} // namespace eacp::Strings
