#include "Common.h"

#include <NanoTest/NanoTest.h>

#include <algorithm>
#include <array>
#include <limits>
#include <string>

using namespace nano;
using namespace eacp;
using namespace eacp::UI;

namespace EditorLinesTests
{
using Affinity = EditorLines::Affinity;

constexpr auto advance = 10.f;

int codepointsIn(std::string_view text)
{
    return (int) std::count_if(text.begin(),
                               text.end(),
                               [](char c)
                               { return !Strings::isUtf8Continuation(c); });
}

// Every codepoint is `scale` tens wide.
struct MeasuredLines
{
    explicit MeasuredLines(std::string text, std::optional<float> width = {})
    {
        lines.setMeasure(measureAt(1.f));
        lines.setWrapWidth(width);
        lines.setText(std::move(text));
        measured.clear();
    }

    EditorLines::Measure measureAt(float scale)
    {
        return [this, scale](std::string_view text)
        {
            measured.add(std::string {text});
            return (float) codepointsIn(text) * advance * scale;
        };
    }

    std::string textOfLine(int index) const
    {
        const auto line = lines.getLine(index);
        return lines.getText().substr((std::size_t) line.start,
                                      (std::size_t) (line.end - line.start));
    }

    Vector<std::string> texts() const
    {
        auto result = Vector<std::string> {};

        for (auto index = 0; index < lines.getLineCount(); ++index)
            result.add(textOfLine(index));

        return result;
    }

    EditorLines lines;
    Vector<std::string> measured;
};

using Texts = Vector<std::string>;

bool sameFragments(const Vector<EditorLines::Fragment>& a,
                   const Vector<EditorLines::Fragment>& b)
{
    return std::equal(a.begin(),
                      a.end(),
                      b.begin(),
                      b.end(),
                      [](const auto& left, const auto& right)
                      {
                          return left.start == right.start && left.end == right.end
                                 && isNear(left.x, right.x);
                      });
}

bool sameLayout(const EditorLines& a, const EditorLines& b)
{
    if (a.getLineCount() != b.getLineCount()
        || a.getWidestLine() != b.getWidestLine())
        return false;

    for (auto index = 0; index < a.getLineCount(); ++index)
    {
        const auto left = a.getLine(index);
        const auto right = b.getLine(index);

        if (left.start != right.start || left.end != right.end
            || !isNear(left.width, right.width)
            || left.wrapsSoftly != right.wrapsSoftly)
            return false;

        if (!sameFragments(a.getFragments(index), b.getFragments(index)))
            return false;
    }

    return true;
}

auto tEmptyText = test("EditorLines/emptyTextIsOneLine") = []
{
    auto untouched = EditorLines {};
    check(untouched.getLineCount() == 1);
    check(untouched.getLine(0).end == 0);
    check(untouched.lineAt(0) == 0);

    auto wrapped = MeasuredLines {"", 50.f};
    check(wrapped.texts() == Texts {""});
    check(wrapped.lines.getFragments(0).empty());
};

auto tLineFeeds = test("EditorLines/lineFeedsSplitParagraphs") = []
{
    auto made = MeasuredLines {"ab\n\ncd"};
    check(made.texts() == Texts {"ab", "", "cd"});
    check(made.lines.getLine(2).start == 4);
    check(!made.lines.getLine(0).wrapsSoftly);
};

auto tTrailingLineFeed = test("EditorLines/trailingLineFeedAddsAnEmptyLine") = []
{
    auto made = MeasuredLines {"ab\n"};
    check(made.texts() == Texts {"ab", ""});
    check(made.lines.getLine(1).start == 3);
    check(made.lines.lineAt(3) == 1);
};

auto tNoWrapping = test("EditorLines/noWrapWidthNeverWraps") = []
{
    auto made = MeasuredLines {"aaa bbb ccc  "};
    check(made.lines.getLineCount() == 1);
    check(isNear(made.lines.getLine(0).width, 130.f));
};

auto tWraps = test("EditorLines/wrapsAtTheLastBreakThatFits") = []
{
    auto made = MeasuredLines {"aaa bbb ccc", 70.f};
    check(made.texts() == Texts {"aaa bbb ", "ccc"});

    const auto first = made.lines.getLine(0);
    check(first.wrapsSoftly);
    check(isNear(first.width, 70.f));
    check(!made.lines.getLine(1).wrapsSoftly);

    made.lines.setWrapWidth(69.f);
    check(made.texts() == Texts {"aaa ", "bbb ", "ccc"});
};

auto tHangingSpaces = test("EditorLines/trailingSpacesHangAtASoftWrap") = []
{
    auto made = MeasuredLines {"aaa      bbb", 30.f};
    check(made.texts() == Texts {"aaa      ", "bbb"});
    check(isNear(made.lines.getLine(0).width, 30.f));
    check(made.lines.getFragments(0).back().end == 9);
};

auto tSpacesAtTheEnd = test("EditorLines/spacesEndingAParagraphNeverWrap") = []
{
    auto made = MeasuredLines {"aaa     ", 50.f};
    check(made.lines.getLineCount() == 1);
    check(isNear(made.lines.getLine(0).width, 50.f));

    made.lines.setWrapWidth(200.f);
    check(isNear(made.lines.getLine(0).width, 80.f));
};

auto tSpacesAsPieces = test("EditorLines/spacesHangWhenEachMayBreak") = []
{
    auto made = MeasuredLines {"aa    bb", 20.f};
    made.lines.setLineBreaker([](std::string_view)
                              { return Vector<int> {3, 4, 5, 6}; });
    check(made.texts() == Texts {"aa    ", "bb"});
    check(isNear(made.lines.getLine(0).width, 20.f));
};

auto tLeadingSpaces = test("EditorLines/leadingSpacesAreKept") = []
{
    auto made = MeasuredLines {"  aaa", 40.f};
    check(made.texts() == Texts {"  ", "aaa"});

    made.lines.setWrapWidth(50.f);
    check(made.texts() == Texts {"  aaa"});
};

auto tLongWord = test("EditorLines/aWordWiderThanTheLineIsSplit") = []
{
    auto made = MeasuredLines {"a bcdefgh i", 30.f};
    check(made.texts() == Texts {"a ", "bcd", "efg", "h i"});

    made.lines.setText("abcdef  gh");
    check(made.texts() == Texts {"abc", "def  ", "gh"});
};

auto tLongWordCodepoints = test("EditorLines/aSplitKeepsCodepointsWhole") = []
{
    const auto accent = std::string {"\xC3\xA9"};
    const auto emoji = std::string {"\xF0\x9F\x98\x80"};

    auto made = MeasuredLines {accent + emoji + accent, 20.f};
    check(made.texts() == Texts {accent + emoji, accent});
};

auto tNoRoom = test("EditorLines/noRoomPlacesOneCodepointALine") = []
{
    for (auto width: {0.f,
                      -50.f,
                      5.f,
                      std::numeric_limits<float>::quiet_NaN(),
                      -std::numeric_limits<float>::infinity()})
    {
        auto made = MeasuredLines {"ab \xC3\xA9", width};
        check(made.texts() == Texts {"a", "b ", "\xC3\xA9"});
    }
};

auto tInfiniteWidth = test("EditorLines/anInfiniteWidthNeverWraps") = []
{
    auto made = MeasuredLines {"aa bb", std::numeric_limits<float>::infinity()};
    check(made.lines.getLineCount() == 1);
    check(isNear(made.lines.getLine(0).width, 50.f));
};

auto tDefaultBreaks = test("EditorLines/defaultBreaks") = []
{
    auto breaks = [](std::string_view text)
    { return EditorLines::defaultLineBreaks(text); };

    check(breaks("").empty());
    check(breaks("word").empty());
    check(breaks("aa  bb\tcc ") == Vector<int> {4, 7});
    check(breaks("well-known") == Vector<int> {5});
    check(breaks("a--b - c") == Vector<int> {3, 5, 7});
    check(breaks("a\xC2\xA0"
                 "b")
              .empty());
};

auto tIdeographBreaks = test("EditorLines/defaultBreaksAroundIdeographs") = []
{
    auto breaks = [](std::string_view text)
    { return EditorLines::defaultLineBreaks(text); };

    const auto ideograph = std::string {"\xE4\xB8\xAD"};
    const auto fullStop = std::string {"\xE3\x80\x82"};
    const auto openQuote = std::string {"\xE3\x80\x8C"};

    check(breaks(ideograph + ideograph) == Vector<int> {3});
    check(breaks("a" + ideograph + "b") == Vector<int> {1, 4});
    check(breaks(ideograph + " " + ideograph) == Vector<int> {4});
    check(breaks(ideograph + fullStop + ideograph) == Vector<int> {6});
    check(breaks(ideograph + openQuote + ideograph) == Vector<int> {3});
};

auto tBreaker = test("EditorLines/theBreakerSeesOneParagraphAtATime") = []
{
    auto made = MeasuredLines {"abcd\nefgh", 20.f};
    auto seen = Texts {};

    made.lines.setLineBreaker(
        [&seen](std::string_view paragraph)
        {
            seen.add(std::string {paragraph});
            return Vector<int> {1};
        });

    check(seen == Texts {"abcd", "efgh"});
    check(made.texts() == Texts {"a", "bc", "d", "e", "fg", "h"});
};

auto tBadBreaker = test("EditorLines/unusableBreaksAreIgnored") = []
{
    auto made = MeasuredLines {"a\xC3\xA9"
                               "bcd",
                               30.f};
    made.lines.setLineBreaker([](std::string_view)
                              { return Vector<int> {-4, 0, 2, 3, 3, 1, 6, 99}; });
    check(made.texts() == Texts {"a\xC3\xA9", "bcd"});
};

auto tLineAt = test("EditorLines/lineAtAnOffset") = []
{
    auto made = MeasuredLines {"aa bb\ncc", 20.f};
    check(made.texts() == Texts {"aa ", "bb", "cc"});

    check(made.lines.lineAt(2) == 0);
    check(made.lines.lineAt(3) == 1);
    check(made.lines.lineAt(3, Affinity::UpperLine) == 0);
    check(made.lines.lineAt(4, Affinity::UpperLine) == 1);

    check(made.lines.lineAt(5) == 1);
    check(made.lines.lineAt(6) == 2);
    check(made.lines.lineAt(6, Affinity::UpperLine) == 2);
    check(made.lines.lineAt(0, Affinity::UpperLine) == 0);
};

auto tSplitsBetweenCodepoints =
    test("EditorLines/aWordIsSplitBetweenCodepoints") = []
{
    auto made = MeasuredLines {"b\xC3\xA9"
                               "b\ncc",
                               20.f};
    check(made.texts() == Texts {"b\xC3\xA9", "b", "cc"});
    check(isNear(made.lines.getLine(0).width, 20.f));
    check(made.lines.lineAt(2) == 0, "inside the codepoint is at its start");
};

auto tClamping = test("EditorLines/outOfRangeIsClamped") = []
{
    constexpr auto lowest = std::numeric_limits<int>::min();
    constexpr auto highest = std::numeric_limits<int>::max();

    auto made = MeasuredLines {"aa bb\ncc", 20.f};

    check(made.lines.lineAt(lowest) == 0);
    check(made.lines.lineAt(highest) == 2);
    check(made.lines.getLine(lowest).start == 0);
    check(made.lines.getLine(highest).start == 6);
    check(made.lines.getFragments(lowest)[0].start == 0);
    check(made.lines.getFragments(highest)[0].start == 6);
};

auto tInvalidUtf8 = test("EditorLines/invalidUtf8") = []
{
    const auto text = std::string {"\x80\x80"
                                   "a\xFF b\xE4\xB8\n\x80\xF0\x9F"};

    for (auto width: {0.f, 10.f, 25.f, 1000.f})
    {
        auto made = MeasuredLines {text, width};
        auto rejoined = std::string {};

        for (auto index = 0; index < made.lines.getLineCount(); ++index)
        {
            const auto line = made.lines.getLine(index);
            const auto isLast = index + 1 == made.lines.getLineCount();

            rejoined += made.textOfLine(index);

            if (!line.wrapsSoftly && !isLast)
                rejoined += '\n';

            const auto fragments = made.lines.getFragments(index);
            check(fragments.empty() ? line.start == line.end
                                    : fragments.back().end == line.end);
        }

        check(rejoined == text);

        for (auto offset = 0; offset <= (int) text.size(); ++offset)
        {
            const auto line = made.lines.getLine(made.lines.lineAt(offset));
            check(offset >= line.start && offset <= line.end);
        }
    }
};

auto tWidestLine = test("EditorLines/widestLine") = []
{
    auto made = MeasuredLines {"aa\nbbbb\ncccc\nd"};
    check(made.lines.getWidestLine() == 1);

    made.lines.setText("aa\nb\ncccc\nd");
    check(made.lines.getWidestLine() == 2);

    // The spaces hanging on the first line do not count.
    auto hanging = MeasuredLines {"a      bb", 20.f};
    check(hanging.lines.getWidestLine() == 1);
};

auto tEditMeasuresOneParagraph = test("EditorLines/anEditMeasuresOneParagraph") = []
{
    auto made = MeasuredLines {"one two\nthree four\nfive six", 60.f};

    made.lines.setText("one two\nthree fours\nfive six");
    check(made.measured == Texts {"fours"});

    const auto fresh = MeasuredLines {"one two\nthree fours\nfive six", 60.f};
    check(sameLayout(made.lines, fresh.lines));
};

auto tEditBreaksOneParagraph = test("EditorLines/anEditBreaksOneParagraph") = []
{
    auto made = MeasuredLines {"one\ntwo\nthree"};
    auto seen = Texts {};

    made.lines.setLineBreaker(
        [&seen](std::string_view paragraph)
        {
            seen.add(std::string {paragraph});
            return Vector<int> {};
        });
    seen.clear();

    made.lines.setText("one\ntoo\nthree");
    check(seen == Texts {"too"});

    seen.clear();
    made.lines.setText("one\ntoo\nthree");
    check(seen.empty());
};

auto tEditSplitsAndJoins = test("EditorLines/splittingAndJoiningParagraphs") = []
{
    auto made = MeasuredLines {"aa bb cc\ndd", 50.f};

    for (const auto* text: {"aa bb \ncc\ndd",
                            "aa bb cc\ndd",
                            "aa bb ccdd",
                            "",
                            "\n\n",
                            "\n",
                            "aa\naa\naa",
                            "aa\naa",
                            "x\naa\naa\ny z y z y z"})
    {
        made.lines.setText(text);
        check(made.lines.getText() == text);

        const auto fresh = MeasuredLines {text, 50.f};
        check(sameLayout(made.lines, fresh.lines));
    }
};

auto tSplitMeasuresNothing =
    test("EditorLines/returnBetweenWordsMeasuresNothing") = []
{
    auto made = MeasuredLines {"aa bb cc\ndd", 50.f};
    made.lines.setText("aa bb \ncc\ndd");
    check(made.measured.empty());
};

auto tWidthMeasuresNothing =
    test("EditorLines/aWidthChangeThatSplitsNoWordMeasuresNothing") = []
{
    auto made = MeasuredLines {"some words and\nmore  here", 200.f};

    for (auto width: {100.f, 50.f, 80.f, 1000.f})
        made.lines.setWrapWidth(width);

    check(made.measured.empty());
};

auto tWidthMeasuresSplitWords =
    test("EditorLines/aWidthChangeMeasuresInsideAWordItSplitsOnce") = []
{
    auto made = MeasuredLines {"some words ab", 200.f};

    made.lines.setWrapWidth(40.f);
    check(made.texts() == Texts {"some ", "word", "s ab"});
    check(made.measured == Texts {"word", "wor", "wo", "w"});

    made.measured.clear();
    made.lines.setWrapWidth(200.f);
    made.lines.setWrapWidth(40.f);
    check(made.measured.empty());
};

auto tWidthChangesMatchFresh = test("EditorLines/widthChangesMatchANewLayout") = []
{
    const auto text = std::string {"some words and\nincomprehensibilities  here"};
    auto made = MeasuredLines {text, 200.f};

    for (auto width: {100.f, 35.f, 0.f, 80.f, 1000.f})
    {
        made.lines.setWrapWidth(width);

        const auto fresh = MeasuredLines {text, width};
        check(sameLayout(made.lines, fresh.lines));
    }

    made.lines.setWrapWidth({});
    check(made.lines.getLineCount() == 2);
};

auto tOnlySplitWordsAreMeasuredInside =
    test("EditorLines/onlyASplitWordIsMeasuredInsideAndOnce") = []
{
    auto made = MeasuredLines {"some words\nhere", 50.f};

    made.lines.lineAt(7);
    made.lines.getLine(1);
    made.lines.getFragments(0);
    check(made.measured.empty());

    made.lines.setWrapWidth(40.f);
    check(made.measured == Texts {"word", "wor", "wo", "w"});

    made.measured.clear();
    made.lines.setWrapWidth(50.f);
    made.lines.setWrapWidth(40.f);
    check(made.measured.empty());
};

auto tFontChange = test("EditorLines/aFontChangeMeasuresEverything") = []
{
    auto made = MeasuredLines {"ab c\nde", 40.f};
    check(made.lines.getLineCount() == 2);

    made.lines.setMeasure(made.measureAt(2.f));
    check(made.measured == Texts {"ab ", "ab", "c", "de"});
    check(made.texts() == Texts {"ab ", "c", "de"});
    check(isNear(made.lines.getLine(1).width, 20.f));
};

auto tBreakerChange = test("EditorLines/aBreakerChangeMeasuresEverything") = []
{
    auto made = MeasuredLines {"ab c\nde"};
    made.lines.setLineBreaker([](std::string_view) { return Vector<int> {1}; });
    check(made.measured == Texts {"a", "b c", "d", "e"});
};

std::string longWord()
{
    auto result = std::string {};

    for (auto index = 0; index < 5000; ++index)
        result += (char) ('a' + index * index / 7 % 26);

    return result;
}

auto tLongRun = test("EditorLines/aVeryLongWordIsMeasuredInShortRuns") = []
{
    auto made = MeasuredLines {""};
    made.lines.setText(longWord());

    check(made.measured.size() < 1000);

    for (const auto& run: made.measured)
        check(run.size() <= 64);

    check(isNear(made.lines.getLine(0).width, 50000.f));

    for (const auto& fragment: made.lines.getFragments(0))
        check(isNear(fragment.x, (float) fragment.start * advance));
};

auto tLongRunSplit =
    test("EditorLines/aVeryLongWordIsNotMeasuredAgainToSplitIt") = []
{
    auto made = MeasuredLines {longWord()};

    made.lines.setWrapWidth(300.f);
    check(made.measured.empty());
    check(made.lines.getLine(1).start == 30);
};

auto tLongRunEdit = test("EditorLines/typingInAVeryLongWordMeasuresOnlyNearby") = []
{
    auto text = longWord();
    auto made = MeasuredLines {text, 300.f};

    text.insert(2500, "Q");
    made.lines.setText(text);

    auto measuredRuns = 0;
    for (const auto& run: made.measured)
        measuredRuns += run.size() > 1 ? 1 : 0;

    check(measuredRuns <= 4);

    const auto fresh = MeasuredLines {text, 300.f};
    check(sameLayout(made.lines, fresh.lines));
};

auto tLongRunPlacement =
    test("EditorLines/aVeryLongWordIsPlacedByItsCodepointsWidths") = []
{
    // Twice as wide alone as inside a run.
    auto lines = EditorLines {[](std::string_view text)
                              {
                                  auto width = 0.f;

                                  for (auto c: text)
                                      width += c == 'i' ? 4.f : 12.f;

                                  return text.size() > 1 ? width * 0.5f : width;
                              }};
    lines.setText(std::string(63, 'i') + "mmmmm");

    lines.setWrapWidth(20.f);
    check(lines.getLine(0).end == 10 && isNear(lines.getLine(0).width, 20.f));

    lines.setWrapWidth(126.f);
    check(lines.getLine(0).end == 63 && isNear(lines.getLine(0).width, 126.f));
};

auto tNarrowingPrefix = test("EditorLines/aWordNarrowerThanItsPrefix") = []
{
    constexpr auto prefixWidths = std::array {0.f, 6.f, 20.f, 8.f, 14.f};

    auto lines = EditorLines {[=](std::string_view text)
                              { return prefixWidths[text.size()]; }};
    lines.setText("abcd");
    check(isNear(lines.getLine(0).width, 14.f));

    lines.setWrapWidth(9.f);
    check(lines.getLineCount() == 2);
    check(lines.getLine(0).end == 3 && isNear(lines.getLine(0).width, 8.f));
};

auto tFragments = test("EditorLines/fragmentsMeetAcrossALine") = []
{
    auto made = MeasuredLines {"ab cd\n\nefghij", 50.f};
    const auto first = made.lines.getFragments(0);

    check(first.size() == 2);
    check(first[0].start == 0 && first[0].end == 3 && isNear(first[0].x, 0.f));
    check(first[1].start == 3 && first[1].end == 5 && isNear(first[1].x, 30.f));

    check(made.lines.getFragments(1).empty());

    const auto split = made.lines.getFragments(3);
    check(split.size() == 1 && split[0].start == 12 && split[0].end == 13);
};

auto tFragmentsOfLongWords =
    test("EditorLines/fragmentsOfASplitVeryLongWordMeet") = []
{
    // Each i takes 9 less when another comes before it.
    auto width = [](std::string_view text)
    {
        auto result = 0.f;

        for (auto index = std::size_t {0}; index < text.size(); ++index)
            result += index > 0 && text[index] == 'i' && text[index - 1] == 'i'
                          ? 1.f
                          : 10.f;

        return result;
    };

    auto text = std::string {};
    for (auto index = 0; index < 400; ++index)
        text += index % 50 < 25 ? 'i' : (char) ('a' + index % 7);

    auto lines = EditorLines {width};
    lines.setWrapWidth(120.f);
    lines.setText(text);

    for (auto line = 0; line < lines.getLineCount(); ++line)
    {
        const auto fragments = lines.getFragments(line);
        check(fragments[0].start == lines.getLine(line).start);
        check(fragments[fragments.size() - 1].end == lines.getLine(line).end);

        for (auto index = 1; index < fragments.size(); ++index)
        {
            const auto& before = fragments[index - 1];
            const auto length = (std::size_t) (before.end - before.start);
            const auto run = text.substr((std::size_t) before.start, length);

            check(fragments[index].start == before.end);
            check(isNear(fragments[index].x, before.x + width(run)));
        }
    }
};

auto tFragmentLookups =
    test("EditorLines/aFragmentIsFoundByOffsetByXAndInARange") = []
{
    auto text = std::string {};
    for (auto index = 0; index < 40; ++index)
        text += std::string((std::size_t) (index % 5 + 1), 'a') + ' ';

    text += std::string(200, 'b');

    for (auto wrapWidth: {std::optional<float> {}, std::optional {95.f}})
    {
        auto made = MeasuredLines {text};
        auto& lines = made.lines;
        lines.setWrapWidth(wrapWidth);

        for (auto line = 0; line < lines.getLineCount(); ++line)
        {
            const auto all = lines.getFragments(line);
            check(!lines.getFragmentBefore(line, all[0].start).has_value());
            check(!lines.getFragmentAt(line, -1.f).has_value());

            for (const auto& fragment: all)
            {
                for (auto offset: {fragment.start + 1, fragment.end})
                    check(lines.getFragmentBefore(line, offset)->start
                          == fragment.start);

                for (auto x: {fragment.x, fragment.x + 1.f})
                    check(lines.getFragmentAt(line, x)->start == fragment.start);
            }

            const auto middle = all.size() / 2;
            const auto last = std::min(middle + 3, all.size() - 1);
            const auto some =
                lines.getFragments(line, all[middle].x + 1.f, all[last].x + 1.f);

            check(some.size() == last - middle + 1);
            check(some[0].start == all[middle].start);
            check(isNear(some[0].x, all[middle].x));
            check(some.back().end == all[last].end);
        }
    }

    auto empty = EditorLines {};
    check(!empty.getFragmentAt(0, 0.f).has_value());
    check(empty.getFragments(0, 0.f, 10.f).empty());
};
} // namespace EditorLinesTests
