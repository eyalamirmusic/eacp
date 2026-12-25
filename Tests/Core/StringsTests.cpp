#include "AllocationCount.h"
#include "Common.h"

#include <eacp/Core/Utils/Strings.h>

#include <array>
#include <clocale>
#include <limits>

using namespace nano;
using eacp::Strings::widen;

// widen() is the one UTF-8 -> wide converter in the framework, so the cases that
// used to differ between the hand-written copies are pinned here: what happens to
// malformed input, and what an astral codepoint becomes on a platform where
// wchar_t is too narrow to hold it. Codepoints are spelled as escapes so nothing
// depends on how the compiler reads this file.

auto tWidenEmpty = test("Strings/widen empty") = [] { check(widen("").empty()); };

auto tWidenAscii =
    test("Strings/widen ASCII") = [] { check(widen("hello") == L"hello"); };

auto tWidenMultiByteBmp = test("Strings/widen multi-byte BMP") = []
{
    check(widen("caf\xC3\xA9") == L"caf\u00E9"); // U+00E9, two bytes
    check(widen("\xE2\x82\xAC") == L"\u20AC"); // U+20AC, three bytes
};

auto tWidenAstral = test("Strings/widen astral codepoint") = []
{
    // U+1F600: one codepoint, but two code units wherever wchar_t is 16 bits.
    const auto wide = widen("\xF0\x9F\x98\x80");

    if constexpr (sizeof(wchar_t) == 2)
    {
        check(wide.size() == 2);
        check(wide[0] == wchar_t(0xD83D));
        check(wide[1] == wchar_t(0xDE00));
    }
    else
    {
        check(wide.size() == 1);
        check(wide[0] == wchar_t(0x1F600));
    }
};

auto tWidenInvalidLeadByte = test("Strings/widen replaces an invalid lead byte") = []
{
    check(widen("a\xFF"
                "b")
          == L"a\uFFFDb");
};

auto tWidenResynchronises =
    test("Strings/widen resumes at the next byte after bad input") = []
{
    // A three-byte lead cut short by text: the truncated sequence is one
    // U+FFFD, and the "ok" after the damage survives.
    check(widen("\xE2\x82"
                "ok")
          == L"\uFFFDok");
};

auto tWidenRejectsOverlong = test("Strings/widen replaces an overlong encoding") = []
{
    // NUL spelled with two bytes: C0 never leads, so each byte is one U+FFFD.
    check(widen("\xC0\x80") == L"\uFFFD\uFFFD");
};

auto tWidenRejectsEncodedSurrogate =
    test("Strings/widen replaces a surrogate half") = []
{
    // U+D800 spelled in UTF-8 (CESU-8): A0 cannot follow ED.
    check(widen("\xED\xA0\x80") == L"\uFFFD\uFFFD\uFFFD");
};

auto tWidenRejectsOutOfRange =
    test("Strings/widen replaces a codepoint past U+10FFFF") = []
{ check(widen("\xF4\x90\x80\x80") == L"\uFFFD\uFFFD\uFFFD\uFFFD"); };

auto tWidenNeverThrows = test("Strings/widen never throws on bad input") = []
{
    // The contract every caller now relies on: no exception, no failure code.
    check(widen("\xFF\xFE\xFD") == L"\uFFFD\uFFFD\uFFFD");
};

// narrow() is the reverse leg, and the failure it has to handle is the mirror
// image: a surrogate half with no partner, which has no scalar value to encode.

using eacp::Strings::narrow;

auto tNarrowEmpty =
    test("Strings/narrow empty") = [] { check(narrow(L"").empty()); };

auto tNarrowAscii =
    test("Strings/narrow ASCII") = [] { check(narrow(L"hello") == "hello"); };

auto tNarrowMultiByteBmp = test("Strings/narrow multi-byte BMP") = []
{
    check(narrow(L"caf\u00E9") == "caf\xC3\xA9");
    check(narrow(L"\u20AC") == "\xE2\x82\xAC");
};

auto tNarrowAstral = test("Strings/narrow astral codepoint") = []
{ check(narrow(L"\U0001F600") == "\xF0\x9F\x98\x80"); };

auto tNarrowUnpairedLead = test("Strings/narrow replaces an unpaired lead") = []
{ check(narrow(std::wstring(1, wchar_t(0xD800))) == "\xEF\xBF\xBD"); };

auto tNarrowUnpairedTrail = test("Strings/narrow replaces an unpaired trail") = []
{ check(narrow(std::wstring(1, wchar_t(0xDC00))) == "\xEF\xBF\xBD"); };

auto tNarrowLeadFollowedByText =
    test("Strings/narrow keeps text after an unpaired lead") = []
{
    auto wide = std::wstring {};
    wide.push_back(wchar_t(0xD83D));
    wide.push_back(L'x');

    check(narrow(wide)
          == "\xEF\xBF\xBD"
             "x");
};

auto tRoundTrip = test("Strings/widen and narrow round-trip valid UTF-8") = []
{
    const auto original = std::string {"caf\xC3\xA9 \xE2\x82\xAC "
                                       "\xF0\x9F\x98\x80 ok"};

    check(narrow(widen(original)) == original);
};

// trim() takes a string_view now, so it absorbs the callers that used to hand it
// a substr of a view without materialising a string first.

using eacp::Strings::trim;

auto tTrim = test("Strings/trim") = []
{
    check(trim("  hello  ") == "hello");
    check(trim("\t\r\nhello\n\r\t") == "hello");
    check(trim("hello") == "hello");
    check(trim("").empty());
    check(trim("   ").empty());
};

auto tTrimAcceptsAView = test("Strings/trim accepts a string_view") = []
{
    const auto text = std::string_view {"[ padded ]"};
    check(trim(text.substr(1, 8)) == "padded");
};

// capitalize/uncapitalize touch the first character only — the whole point is
// that "Escape" must not become "ESCAPE".

auto tCapitalize = test("Strings/capitalize") = []
{
    check(eacp::Strings::capitalize("s") == "S");
    check(eacp::Strings::capitalize("escape") == "Escape");
    check(eacp::Strings::capitalize("Escape") == "Escape");
    check(eacp::Strings::capitalize("F5") == "F5");
    check(eacp::Strings::capitalize("myApiName") == "MyApiName");
    check(eacp::Strings::capitalize("+") == "+");
    check(eacp::Strings::capitalize("").empty());
};

auto tUncapitalize = test("Strings/uncapitalize") = []
{
    check(eacp::Strings::uncapitalize("Clock") == "clock");
    check(eacp::Strings::uncapitalize("clock") == "clock");
    check(eacp::Strings::uncapitalize("ABC") == "aBC");
    check(eacp::Strings::uncapitalize("").empty());
};

auto tToLower = test("Strings/toLower") = []
{
    check(eacp::Strings::toLower(".WAV") == ".wav");
    check(eacp::Strings::toLower("MiXeD") == "mixed");
    check(eacp::Strings::toLower("").empty());
};

using eacp::Strings::isAsciiAlphanumeric;
using eacp::Strings::isAsciiDigit;
using eacp::Strings::isAsciiLetter;

constexpr auto firstNonAsciiByte = 0x80;
constexpr auto lastByte = 0xFF;
constexpr auto nulByte = char {0x00};
constexpr auto deleteByte = char {0x7F};

auto tIsAsciiDigit = test("Strings/isAsciiDigit") = []
{
    for (auto c: std::string_view {"0123456789"})
        check(isAsciiDigit(c));

    for (auto c: std::string_view {"aZ/:. -+"})
        check(!isAsciiDigit(c));

    check(!isAsciiDigit(nulByte));
    check(!isAsciiDigit(deleteByte));
};

auto tIsAsciiLetter = test("Strings/isAsciiLetter accepts both cases") = []
{
    for (auto c: std::string_view {"abcxyzABCXYZ"})
        check(isAsciiLetter(c));

    for (auto c: std::string_view {"09@[`{_ -"})
        check(!isAsciiLetter(c));

    check(!isAsciiLetter(nulByte));
    check(!isAsciiLetter(deleteByte));
};

auto tIsAsciiAlphanumeric = test("Strings/isAsciiAlphanumeric") = []
{
    for (auto c: std::string_view {"azAZ09"})
        check(isAsciiAlphanumeric(c));

    for (auto c: std::string_view {"/:@[`{_ -.~"})
        check(!isAsciiAlphanumeric(c));

    check(!isAsciiAlphanumeric(nulByte));
    check(!isAsciiAlphanumeric(deleteByte));
};

auto tAsciiTestsRejectHighBytes =
    test("Strings/ASCII character tests reject every byte above 0x7F") = []
{
    for (auto byte = firstNonAsciiByte; byte <= lastByte; ++byte)
    {
        const auto asChar = static_cast<char>(byte);

        if constexpr (std::is_signed_v<char>)
            check(asChar < 0);

        check(!isAsciiDigit(asChar));
        check(!isAsciiLetter(asChar));
        check(!isAsciiAlphanumeric(asChar));
    }
};

auto tTryParseInteger = test("Strings/tryParse integers are strict") = []
{
    using eacp::Strings::tryParse;

    check(tryParse<int>("42") == 42);
    check(tryParse<int>("-7") == -7);
    check(!tryParse<int>("4x"));
    check(!tryParse<int>(" 4"));
    check(!tryParse<int>(""));
    check(!tryParse<unsigned>("-1"));
};

auto tTryParseFloating = test("Strings/tryParse reads float and double") = []
{
    using eacp::Strings::tryParse;

    check(tryParse<double>("1.5") == 1.5);
    check(tryParse<double>("-0.25") == -0.25);
    check(tryParse<double>("1e3") == 1000.0);
    check(tryParse<double>(".5") == 0.5);
    check(tryParse<float>("2.5") == 2.5f);
    check(tryParse<double>("inf").has_value());
};

auto tTryParseFloatingStrict =
    test("Strings/tryParse floating rejects what from_chars would") = []
{
    using eacp::Strings::tryParse;

    check(!tryParse<double>(""));
    check(!tryParse<double>("-"));
    check(!tryParse<double>("1.5x"));
    check(!tryParse<double>("1e"));
    check(!tryParse<double>(" 1.5"));
    check(!tryParse<double>("1.5 "));
    check(!tryParse<double>("+1.5"));
    check(!tryParse<double>("0x10"));
    check(!tryParse<double>("1,5"));
    check(!tryParse<double>("--1"));
    check(!tryParse<double>(std::string_view {"1\0"
                                              "5",
                                              3}));
    check(!tryParse<float>("1e60"));
    check(!tryParse<double>("1e400"));
};

auto tTryParseFloatingLocale =
    test("Strings/tryParse floating ignores a comma-decimal locale") = []
{
    auto previous = std::string {std::setlocale(LC_NUMERIC, nullptr)};

    // Passes trivially where no such locale is installed.
    for (auto name: {"de_DE.UTF-8", "de_DE", "German_Germany"})
    {
        if (std::setlocale(LC_NUMERIC, name) == nullptr)
            continue;

        check(eacp::Strings::tryParse<double>("1.5") == 1.5);
        check(!eacp::Strings::tryParse<double>("1,5"));
        break;
    }

    std::setlocale(LC_NUMERIC, previous.c_str());
};

auto tTryParseFloatingView = test("Strings/tryParse reads only the view") = []
{
    // The view's end is not a terminator, so this proves the copy is bounded.
    auto text = std::string_view {"2.5junk"}.substr(0, 3);
    check(eacp::Strings::tryParse<double>(text) == 2.5);
};

auto tTryParseBool = test("Strings/tryParseBool") = []
{
    using eacp::Strings::tryParseBool;

    for (auto word: {"true", "TRUE", "Yes", "on", "1"})
        check(tryParseBool(word) == true);

    for (auto word: {"false", "False", "NO", "off", "0"})
        check(tryParseBool(word) == false);

    for (auto word: {"", "maybe", "2", " true", "yes "})
        check(!tryParseBool(word).has_value());
};

auto tLastNonEmptyLineEmpty = test("Strings/lastNonEmptyLine of nothing") = []
{
    using eacp::Strings::lastNonEmptyLine;

    check(lastNonEmptyLine("").empty());
    check(lastNonEmptyLine(" \t\r\n\n  ").empty());
};

auto tLastNonEmptyLineSingle = test("Strings/lastNonEmptyLine of one line") = []
{
    using eacp::Strings::lastNonEmptyLine;

    check(lastNonEmptyLine("only") == "only");
    check(lastNonEmptyLine("  indented  ") == "  indented");
};

auto tLastNonEmptyLineTrailingBlanks =
    test("Strings/lastNonEmptyLine skips trailing blank lines") = []
{
    using eacp::Strings::lastNonEmptyLine;

    check(lastNonEmptyLine("first\nsecond \t\n\n   \n") == "second");
    check(lastNonEmptyLine("first\r\nsecond\r\n\r\n") == "second");
};

auto tLineContainingFirst = test("Strings/lineContaining on the first line") = []
{
    check(eacp::Strings::lineContaining("a error: x\nb\nc", "error:")
          == "a error: x");
};

auto tLineContainingMiddle = test("Strings/lineContaining on a middle line") = []
{
    using eacp::Strings::lineContaining;

    check(lineContaining("a\nb error: y\nc", "error:") == "b error: y");
    check(lineContaining("a\r\nb error: y\r\nc", "error:") == "b error: y");
};

auto tLineContainingLast =
    test("Strings/lineContaining on an unterminated last line") = []
{
    check(eacp::Strings::lineContaining("a\nb\nc error: z", "error:")
          == "c error: z");
};

auto tLineContainingFirstMatch =
    test("Strings/lineContaining takes the first match") = []
{ check(eacp::Strings::lineContaining("one x\ntwo x", "x") == "one x"); };

auto tLineContainingAbsent = test("Strings/lineContaining an absent needle") = []
{
    using eacp::Strings::lineContaining;

    check(lineContaining("a\nb", "error:").empty());
    check(lineContaining("", "error:").empty());
};

auto tLineContainingEmptyNeedle =
    test("Strings/lineContaining an empty needle matches the first line") = []
{
    using eacp::Strings::lineContaining;

    check(lineContaining("first\nsecond", "") == "first");
    check(lineContaining("\nsecond", "").empty());
    check(lineContaining("", "").empty());
};

auto tParseHexWithAndWithoutPrefix =
    test("Strings/parseHex with and without 0x") = []
{
    using eacp::Strings::parseHex;
    check(parseHex("0x64dc") == std::uint64_t {0x64dc});
    check(parseHex("0X64DC") == std::uint64_t {0x64dc});
    check(parseHex("ffffffffffffffff") == std::uint64_t {0xffffffffffffffff});
    check(parseHex("0") == std::uint64_t {0});
};

auto tParseHexRejects = test("Strings/parseHex rejects what is not hex") = []
{
    using eacp::Strings::parseHex;
    check(!parseHex("").has_value());
    check(!parseHex("0x").has_value());
    check(!parseHex("12g4").has_value());
    check(!parseHex(" 12").has_value());
    check(!parseHex("10000000000000000").has_value());
};

auto tToUpper = test("Strings/toUpper is ASCII only") = []
{
    using eacp::Strings::toUpper;
    check(toUpper("0ea5e0bc-c597") == "0EA5E0BC-C597");
    check(toUpper("") == "");
    check(toUpper("caf\xC3\xA9") == "CAF\xC3\xA9");
};

auto tSplitKeepsEmptyPieces = test("Strings/split keeps empty pieces") = []
{
    using eacp::Strings::split;
    using Pieces = eacp::Vector<std::string>;
    check(split("a,b,,c", ',') == Pieces {"a", "b", "", "c"});
    check(split("", ',') == Pieces {""});
    check(split("abc", ',') == Pieces {"abc"});
    check(split(",", ',') == Pieces {"", ""});
};

auto tSplitStopsAtMaximumParts = test("Strings/split leaves the rest whole") = []
{
    using eacp::Strings::split;
    using Pieces = eacp::Vector<std::string>;
    check(split("FUNC 64cc 1c 0 Ns::f(int a, int b)", ' ', 5)
          == Pieces {"FUNC", "64cc", "1c", "0", "Ns::f(int a, int b)"});
    check(split("a b", ' ', 5) == Pieces {"a", "b"});
    check(split("a b c", ' ', 1) == Pieces {"a b c"});
};

auto tJoin = test("Strings/join puts the separator between parts") = []
{
    using eacp::Strings::join;
    check(join({"Tamber", "2.1.0-1a2b3c4", "macOS"}, "  ")
          == "Tamber  2.1.0-1a2b3c4  macOS");
    check(join({}, ", ").empty());
    check(join({"a", "", "b"}, ",") == "a,,b");
};

auto tFormatPadsToAWidthGivenAtRunTime =
    test("Strings/format pads to a width given at run time") = []
{
    constexpr auto columnWidth = 6;
    check(eacp::Strings::format("{:<{}}|", "#1", columnWidth) == "#1    |");
};

auto tToHexWritesLowercasePairs = test("Strings/toHex writes two digits a byte") = []
{
    const auto bytes = std::array<std::uint8_t, 4> {0x00, 0x0a, 0xab, 0xff};

    check(eacp::Strings::toHex(bytes) == "000aabff");
    check(eacp::Strings::toHex({}).empty());
    check(eacp::Strings::parseHex(eacp::Strings::toHex(bytes)) == 0x000aabffu);
};

auto tFormatHexPadsToTheWidthOfItsType =
    test("Strings/formatHex pads to two digits a byte of its type") = []
{
    using eacp::Strings::formatHex;

    check(formatHex(std::uint8_t {0x0a}) == "0a");
    check(formatHex(std::uint16_t {0xabc}) == "0abc");
    check(formatHex(std::uint32_t {0xabc}) == "00000abc");
    check(formatHex(std::uint64_t {0xcbf29ce484222325ull}) == "cbf29ce484222325");
};

auto tFormatHexWritesZeroAndMaximum =
    test("Strings/formatHex writes zero and the maximum") = []
{
    using eacp::Strings::formatHex;

    check(formatHex(std::uint8_t {0}) == "00");
    check(formatHex(std::uint64_t {0}) == "0000000000000000");
    check(formatHex(std::numeric_limits<std::uint8_t>::max()) == "ff");
    check(formatHex(std::numeric_limits<std::uint16_t>::max()) == "ffff");
    check(formatHex(std::numeric_limits<std::uint32_t>::max()) == "ffffffff");
    check(formatHex(std::numeric_limits<std::uint64_t>::max())
          == "ffffffffffffffff");
};

auto tFormatHexWritesTheBitPatternOfASignedValue =
    test("Strings/formatHex writes the bit pattern of a signed value") = []
{
    constexpr auto accessDeniedResult = std::int32_t {-2147024891};

    check(eacp::Strings::formatHex(accessDeniedResult) == "80070005");
    check(eacp::Strings::formatHex(std::int8_t {-1}) == "ff");
};

namespace
{
constexpr auto replacementUtf8 = std::string_view {"\xEF\xBF\xBD"};

std::u32string decodeEveryCodepoint(std::string_view text)
{
    auto codepoints = std::u32string {};

    for (auto index = std::size_t {0}; index < text.size();)
        codepoints += eacp::Strings::decodeUtf8(text, index);

    return codepoints;
}

std::string utf8Of(char32_t codepoint)
{
    auto text = std::string {};
    eacp::Strings::appendUtf8(text, codepoint);
    return text;
}
} // namespace

auto tDecodeUtf8Advances =
    test("Strings/decodeUtf8 reads one codepoint and advances past it") = []
{
    const auto text = std::string_view {"a\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80"};
    auto index = std::size_t {0};

    check(eacp::Strings::decodeUtf8(text, index) == U'a');
    check(index == 1);
    check(eacp::Strings::decodeUtf8(text, index) == char32_t {0xE9});
    check(index == 3);
    check(eacp::Strings::decodeUtf8(text, index) == char32_t {0x20AC});
    check(index == 6);
    check(eacp::Strings::decodeUtf8(text, index) == U'\U0001F600');
    check(index == 10);
};

auto tDecodeUtf8MaximalSubparts =
    test("Strings/decodeUtf8 replaces each maximal subpart once") = []
{
    const auto replaced = [](std::size_t count)
    { return std::u32string(count, eacp::Strings::replacementCharacter); };

    check(decodeEveryCodepoint("\xF7\xBF\xBF\xBF") == replaced(4));
    check(decodeEveryCodepoint("\xED\xA0\x80") == replaced(3));
    check(decodeEveryCodepoint("\xC0\x80") == replaced(2));
    check(decodeEveryCodepoint("\xF0\x80\x80\x80") == replaced(4));
    check(decodeEveryCodepoint("\xF4\x90\x80\x80") == replaced(4));
    check(decodeEveryCodepoint("\xE2\x82"
                               "A")
          == replaced(1) + U"A");
    check(decodeEveryCodepoint("\xF0\x9F\x98") == replaced(1));
    check(decodeEveryCodepoint("\x80\xBF") == replaced(2));
};

auto tDecodeUtf8EmbeddedNul = test("Strings/decodeUtf8 reads an embedded NUL") = []
{
    check(decodeEveryCodepoint(std::string_view {"a\0b", 3})
          == std::u32string {U'a', U'\0', U'b'});
};

auto tAppendUtf8 = test("Strings/appendUtf8 encodes and replaces invalid") = []
{
    check(utf8Of(U'A') == "A");
    check(utf8Of(0xE9) == "\xC3\xA9");
    check(utf8Of(0x20AC) == "\xE2\x82\xAC");
    check(utf8Of(0x1F600) == "\xF0\x9F\x98\x80");
    check(utf8Of(0x10FFFF) == "\xF4\x8F\xBF\xBF");
    check(utf8Of(0xD800) == replacementUtf8);
    check(utf8Of(0xDFFF) == replacementUtf8);
    check(utf8Of(0x110000) == replacementUtf8);
};

auto tIsUtf8Continuation = test("Strings/isUtf8Continuation") = []
{
    for (auto byte = 0; byte <= 0xFF; ++byte)
        check(eacp::Strings::isUtf8Continuation(static_cast<char>(byte))
              == (byte >= 0x80 && byte <= 0xBF));
};

auto tIsValidUtf8 = test("Strings/isValidUtf8") = []
{
    using eacp::Strings::isValidUtf8;

    check(isValidUtf8(""));
    check(isValidUtf8("caf\xC3\xA9 \xF0\x9F\x98\x80"));
    check(isValidUtf8(replacementUtf8));
    check(isValidUtf8(std::string_view {"a\0b", 3}));

    for (auto bad:
         {"\xF7\xBF\xBF\xBF", "\xED\xA0\x80", "\xC0\x80", "\xE2\x82", "\xFF"})
        check(!isValidUtf8(bad));
};

auto tSanitizeUtf8 = test("Strings/sanitizeUtf8 replaces only what is invalid") = []
{
    using eacp::Strings::sanitizeUtf8;

    const auto valid = std::string {"caf\xC3\xA9 \xF0\x9F\x98\x80"};
    const auto withNul = std::string_view {"a\0b", 3};

    check(sanitizeUtf8(valid) == valid);
    check(sanitizeUtf8(withNul) == withNul);
    check(sanitizeUtf8("a\xFF"
                       "b")
          == "a\xEF\xBF\xBD"
             "b");
    check(sanitizeUtf8("\xED\xA0\x80") == "\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD");
    check(eacp::Strings::isValidUtf8(sanitizeUtf8("\xF0\x9F\x98"
                                                  "x\xC0")));
};

namespace
{
struct Utf8Case
{
    std::string_view bytes;
    int replacements = 0;
};

constexpr auto utf8Cases = std::array {
    Utf8Case {"\xC3\xA9"},
    Utf8Case {"\xE2\x82\xAC"},
    Utf8Case {"\xF0\x9F\x98\x80"},
    Utf8Case {"\xD7\xA9\xD7\x9C"},
    Utf8Case {"\xC3", 1},
    Utf8Case {"\xE2\x82", 1},
    Utf8Case {"\xF0\x9F\x98", 1},
    Utf8Case {"\xC0\x80", 2},
    Utf8Case {"\xE0\x80\x80", 3},
    Utf8Case {"\xF0\x80\x80\x80", 4},
    Utf8Case {"\xED\xA0\x80", 3},
    Utf8Case {"\xF4\x90\x80\x80", 4},
    Utf8Case {"\x80", 1},
    Utf8Case {"\xBF\x80", 2},
    Utf8Case {"\xFF", 1},
};

constexpr auto longestAsciiRun = 70;

std::string asciiRun(int length)
{
    constexpr auto stride = 37;
    auto text = std::string {};

    for (auto index = 0; index < length; ++index)
        text += static_cast<char>(index * stride % 0x80);

    return text;
}

std::string sanitizedForm(const Utf8Case& entry)
{
    if (entry.replacements == 0)
        return std::string {entry.bytes};

    auto text = std::string {};

    for (auto count = 0; count < entry.replacements; ++count)
        text += replacementUtf8;

    return text;
}

void checkUtf8Text(const std::string& text, const std::string& sanitized)
{
    check(eacp::Strings::isValidUtf8(text) == (text == sanitized));
    check(eacp::Strings::sanitizeUtf8(text) == sanitized);
}
} // namespace

auto tUtf8AsciiRuns = test("Strings/ASCII of any length is valid UTF-8") = []
{
    for (auto length = 0; length <= longestAsciiRun; ++length)
        checkUtf8Text(asciiRun(length), asciiRun(length));
};

auto tUtf8AfterAsciiRun =
    test("Strings/UTF-8 is checked after an ASCII run of any length") = []
{
    for (const auto& entry: utf8Cases)
    {
        const auto bytes = std::string {entry.bytes};
        const auto sanitized = sanitizedForm(entry);

        for (auto length = 0; length <= longestAsciiRun; ++length)
        {
            const auto before = asciiRun(length);
            const auto after = asciiRun(longestAsciiRun - length);

            checkUtf8Text(before + bytes, before + sanitized);
            checkUtf8Text(before + bytes + after, before + sanitized + after);
            checkUtf8Text("\xFF" + before + bytes + after,
                          std::string {replacementUtf8} + before + sanitized
                              + after);
        }
    }
};

auto tTruncateUtf8 = test("Strings/truncateUtf8 never splits a sequence") = []
{
    using eacp::Strings::truncateUtf8;

    const auto cafe = std::string_view {"caf\xC3\xA9"};

    check(truncateUtf8(cafe, 10) == cafe);
    check(truncateUtf8(cafe, 5) == cafe);
    check(truncateUtf8(cafe, 4) == "caf");
    check(truncateUtf8(cafe, 3) == "caf");
    check(truncateUtf8(cafe, 0).empty());
    check(truncateUtf8("\xF0\x9F\x98\x80", 3).empty());
    check(truncateUtf8("ab\xF0\x9F\x98\x80", 5) == "ab");
    check(truncateUtf8("a\x80\x80\x80\x80", 3) == "a\x80\x80");
};

auto tToUtf16 = test("Strings/toUtf16 writes surrogate pairs") = []
{
    using eacp::Strings::toUtf16;

    check(toUtf16("").empty());
    check(toUtf16("a\xF0\x9F\x98\x80") == u"a\U0001F600");
    check(toUtf16("caf\xC3\xA9") == u"caf\xE9");
    check(toUtf16("\xED\xA0\x80") == u"\xFFFD\xFFFD\xFFFD");
    check(toUtf16("a\xFF") == u"a\xFFFD");
};

auto tAppendUtf16 = test("Strings/appendUtf16 replaces a surrogate") = []
{
    auto units = std::u16string {};
    eacp::Strings::appendUtf16(units, 0x1F600);
    eacp::Strings::appendUtf16(units, 0xDC00);

    check(units == u"\U0001F600\xFFFD");
};

auto tToUtf8FromUtf16 = test("Strings/toUtf8 replaces unpaired surrogates") = []
{
    using eacp::Strings::toUtf8;

    check(toUtf8(u"caf\xE9 \U0001F600") == "caf\xC3\xA9 \xF0\x9F\x98\x80");
    check(toUtf8(std::u16string(1, char16_t(0xD800))) == replacementUtf8);
    check(toUtf8(std::u16string(1, char16_t(0xDC00))) == replacementUtf8);
    check(toUtf8(std::u16string {char16_t(0xD83D), u'x'})
          == "\xEF\xBF\xBD"
             "x");
    check(toUtf8(std::u16string {char16_t(0xDE00), char16_t(0xD83D)})
          == "\xEF\xBF\xBD\xEF\xBF\xBD");
};

auto tDecodeUtf16 = test("Strings/decodeUtf16 reads a pair as one codepoint") = []
{
    const auto text = std::u16string {u"a\U0001F600"};
    auto index = std::size_t {0};

    check(eacp::Strings::decodeUtf16(text, index) == U'a');
    check(eacp::Strings::decodeUtf16(text, index) == U'\U0001F600');
    check(index == 3);
};

auto tUtf16RoundTrip = test("Strings/toUtf16 and toUtf8 round-trip valid text") = []
{
    const auto original = std::string {"caf\xC3\xA9 \xE2\x82\xAC \xF0\x9F\x98\x80"};
    check(eacp::Strings::toUtf8(eacp::Strings::toUtf16(original)) == original);
};

auto tAsciiCaseChars = test("Strings/toLowerAscii and toUpperAscii") = []
{
    using eacp::Strings::toLowerAscii;
    using eacp::Strings::toUpperAscii;

    check(toLowerAscii('A') == 'a');
    check(toLowerAscii('Z') == 'z');
    check(toLowerAscii('a') == 'a');
    check(toLowerAscii('@') == '@');
    check(toLowerAscii('[') == '[');
    check(toUpperAscii('a') == 'A');
    check(toUpperAscii('z') == 'Z');
    check(toUpperAscii('`') == '`');
    check(toUpperAscii('{') == '{');
};

auto tCaseIgnoresLocale =
    test("Strings/case changes leave bytes above 0x7F alone in any locale") = []
{
    auto previous = std::string {std::setlocale(LC_CTYPE, nullptr)};

    for (auto name: {"en_US.ISO8859-1", "de_DE.ISO8859-1", "en_US.ISO-8859-1"})
        if (std::setlocale(LC_CTYPE, name) != nullptr)
            break;

    for (auto byte = firstNonAsciiByte; byte <= lastByte; ++byte)
    {
        const auto asChar = static_cast<char>(byte);
        const auto text = std::string(1, asChar);

        check(eacp::Strings::toLowerAscii(asChar) == asChar);
        check(eacp::Strings::toUpperAscii(asChar) == asChar);
        check(eacp::Strings::toLower(text) == text);
        check(eacp::Strings::toUpper(text) == text);
        check(eacp::Strings::capitalize(text) == text);
        check(eacp::Strings::uncapitalize(text) == text);
        check(!eacp::Strings::isAsciiSpace(asChar));
    }

    check(!eacp::Strings::equalsCaseInsensitive("\xC9", "\xE9"));

    std::setlocale(LC_CTYPE, previous.c_str());
};

auto tIsAsciiSpace = test("Strings/isAsciiSpace") = []
{
    using eacp::Strings::isAsciiSpace;

    for (auto c: std::string_view {" \t\n\v\f\r"})
        check(isAsciiSpace(c));

    for (auto c: std::string_view {"a0_\x1C\x1F"})
        check(!isAsciiSpace(c));

    check(!isAsciiSpace(nulByte));
    check(!isAsciiSpace(deleteByte));
};

auto tEqualsCaseInsensitive = test("Strings/equalsCaseInsensitive") = []
{
    using eacp::Strings::equalsCaseInsensitive;

    check(equalsCaseInsensitive("Content-Length", "content-LENGTH"));
    check(equalsCaseInsensitive("", ""));
    check(!equalsCaseInsensitive("abc", "abcd"));
    check(!equalsCaseInsensitive("abc", "abd"));
    check(!equalsCaseInsensitive("@", "`"));
};

auto tStringsContains = test("Strings/contains") = []
{
    using eacp::Strings::contains;

    check(contains("Content-Length: 12", "Length"));
    check(contains("abc", "abc"));
    check(contains("abc", ""));
    check(contains("", ""));
    check(!contains("", "a"));
    check(!contains("abc", "abcd"));
    check(!contains("abc", "ABC"));
    check(contains(std::string_view {"a\0b", 3}, std::string_view {"\0b", 2}));
};

auto tStringsCountOccurrences = test("Strings/countOccurrences") = []
{
    using eacp::Strings::countOccurrences;

    check(countOccurrences("a b a c a", "a") == 3);
    check(countOccurrences("aaaa", "aa") == 2);
    check(countOccurrences("aaa", "aa") == 1);
    check(countOccurrences("abc", "abc") == 1);
    check(countOccurrences("abc", "abcd") == 0);
    check(countOccurrences("abc", "") == 0);
    check(countOccurrences("", "a") == 0);
    check(
        countOccurrences(std::string_view {"\0x\0x", 4}, std::string_view {"\0x", 2})
        == 2);
};

auto tStringsAsBytes = test("Strings/asBytes views the text's bytes") = []
{
    const auto text = std::string {"a\0\xFF", 3};
    const auto bytes = eacp::Strings::asBytes(text);

    check(bytes.size() == 3);
    check(bytes.data() == reinterpret_cast<const std::uint8_t*>(text.data()));
    check(bytes[0] == 'a' && bytes[1] == 0 && bytes[2] == 0xFF);
    check(eacp::Strings::asBytes("").size() == 0);
};

auto tEqualsCaseInsensitiveAllocatesNothing =
    test("Strings/equalsCaseInsensitive allocates nothing") = []
{
    const auto left = std::string(64, 'A');
    const auto right = std::string(64, 'a');
    auto counter = AllocationCount {};

    check(eacp::Strings::equalsCaseInsensitive(left, right));
    check(counter.bytes() == 0);
};

auto tStartsEndsWithCaseInsensitive =
    test("Strings/startsWith and endsWith case-insensitively") = []
{
    using eacp::Strings::endsWithCaseInsensitive;
    using eacp::Strings::startsWithCaseInsensitive;

    check(startsWithCaseInsensitive("HTTP/1.1", "http/"));
    check(startsWithCaseInsensitive("abc", ""));
    check(!startsWithCaseInsensitive("ab", "abc"));
    check(!startsWithCaseInsensitive("xhttp", "http"));
    check(endsWithCaseInsensitive("Song.WAV", ".wav"));
    check(endsWithCaseInsensitive("abc", ""));
    check(!endsWithCaseInsensitive("wav", ".wav"));
    check(!endsWithCaseInsensitive("song.wave", ".wav"));
};

auto tTrimmedView = test("Strings/trimmedView strips ASCII whitespace") = []
{
    using eacp::Strings::trimmedView;

    const auto text = std::string_view {"\v\f padded \t\r\n"};
    const auto trimmed = trimmedView(text);

    check(trimmed == "padded");
    check(trimmed.data() == text.data() + 3);
    check(trimmedView("").empty());
    check(trimmedView(" \t ").empty());
    check(trimmedView("a") == "a");
    check(eacp::Strings::trim("\fx\v") == "x");
};

auto tTrimmedViewCharacters =
    test("Strings/trimmedView strips only the characters given") = []
{
    using eacp::Strings::trimmedView;

    check(trimmedView(" \tvalue\r\n\t ", " \t") == "value\r\n");
    check(trimmedView("--x--", "-") == "x");
    check(trimmedView("----", "-").empty());
    check(trimmedView("x", "") == "x");
};

auto tNextLine = test("Strings/nextLine splits on LF and drops a CR") = []
{
    auto rest = std::string_view {"a\r\nb\n\nc"};

    check(eacp::Strings::nextLine(rest) == "a");
    check(eacp::Strings::nextLine(rest) == "b");
    check(eacp::Strings::nextLine(rest).empty());
    check(!rest.empty());
    check(eacp::Strings::nextLine(rest) == "c");
    check(rest.empty());
};

auto tForEachLine = test("Strings/forEachLine adds no line for a final LF") = []
{
    auto collect = [](std::string_view text)
    {
        auto lines = std::vector<std::string> {};
        eacp::Strings::forEachLine(
            text, [&](std::string_view line) { lines.emplace_back(line); });
        return lines;
    };

    check(collect("").empty());
    check(collect("one\n") == std::vector<std::string> {"one"});
    check(collect("one\r\ntwo") == std::vector<std::string> {"one", "two"});
    check(collect("\n\n") == std::vector<std::string> {"", ""});
    check(collect("\r") == std::vector<std::string> {""});
};

auto tPercentDecode = test("Strings/percentDecode") = []
{
    using eacp::Strings::percentDecode;

    check(percentDecode("a%20b") == "a b");
    check(percentDecode("%41%2b%2F") == "A+/");
    check(percentDecode("a+b") == "a+b");
    check(percentDecode("%zz") == "%zz");
    check(percentDecode("%4") == "%4");
    check(percentDecode("%") == "%");
    check(percentDecode("100%") == "100%");
    check(percentDecode("%%41") == "%A");
    check(percentDecode("%00") == std::string(1, '\0'));
    check(percentDecode("%C3%A9") == "\xC3\xA9");
};

auto tFixedTypeParsesAreStrict =
    test("Strings/tryParseInt and tryParseFloat are strict") = []
{
    using eacp::Strings::tryParseFloat;
    using eacp::Strings::tryParseInt;

    check(tryParseInt("42") == 42);
    check(tryParseInt("-7") == -7);
    check(!tryParseInt("12abc"));
    check(!tryParseInt(" 12"));
    check(!tryParseInt("12 "));
    check(!tryParseInt("+1"));
    check(!tryParseInt("99999999999"));
    check(tryParseFloat("2.5") == 2.5f);
    check(!tryParseFloat("1e999"));
    check(!tryParseFloat("2.5px"));
    check(!tryParseFloat(" 2.5"));
    check(eacp::Strings::parseIntOr("x", 7) == 7);
    check(eacp::Strings::parseIntOr("") == 0);
    check(eacp::Strings::parseFloatOr("1.5") == 1.5f);
    check(eacp::Strings::parseFloatOr("50%", 3.f) == 3.f);
};

auto tTryParseWholeNumber =
    test("Strings/tryParseWholeNumber takes digits and nothing else") = []
{
    using eacp::Strings::tryParseWholeNumber;

    check(tryParseWholeNumber("0") == 0);
    check(tryParseWholeNumber("123") == 123);
    check(tryParseWholeNumber("1aF", 16) == 0x1af);
    check(tryParseWholeNumber("9223372036854775807")
          == std::numeric_limits<std::int64_t>::max());

    for (auto bad: {"", "-1", "-0", "+1", " 1", "1 ", "1a", "9223372036854775808"})
        check(!tryParseWholeNumber(bad));

    check(!tryParseWholeNumber("0x10", 16));
};
