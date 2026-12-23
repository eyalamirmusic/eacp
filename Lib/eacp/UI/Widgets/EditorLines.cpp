#include "EditorLines.h"

#include <algorithm>

namespace eacp::UI
{
namespace
{
// Absorbs the rounding in a sum of widths compared with the same sum.
constexpr auto wrapTolerance = 1.0 / 64.0;

constexpr auto maxCodepointsPerRun = 64;

constexpr auto noLineStartsWith = std::u32string_view {
    U"!),.:;?]}\u2019\u201D\u2026\u3001\u3002\u3005\u3009\u300B\u300D\u300F\u3011"
    U"\u3015\u3017\u3099\u309A\u30FC\uFF01\uFF09\uFF0C\uFF0E\uFF1A\uFF1B\uFF1F"
    U"\uFF3D\uFF5D\uFE0E\uFE0F\u200D"};

constexpr auto noLineEndsWith = std::u32string_view {
    U"([{\u2018\u201C\u3008\u300A\u300C\u300E\u3010\u3014\u3016\uFF08\uFF3B\uFF5B"
    U"\u200D"};

bool contains(std::u32string_view set, char32_t codepoint)
{
    return set.find(codepoint) != std::u32string_view::npos;
}

bool isBetween(char32_t codepoint, char32_t first, char32_t last)
{
    return codepoint >= first && codepoint <= last;
}

bool isBreakingSpace(char32_t codepoint)
{
    constexpr auto figureSpace = char32_t {0x2007};

    return codepoint == U' ' || codepoint == U'\t' || codepoint == 0x1680
           || (isBetween(codepoint, 0x2000, 0x200B) && codepoint != figureSpace)
           || codepoint == 0x205F || codepoint == 0x3000;
}

bool isBreakingHyphen(char32_t codepoint)
{
    return codepoint == U'-' || codepoint == 0x2010;
}

// Han, kana, bopomofo and Hangul syllables.
bool isIdeographic(char32_t codepoint)
{
    return isBetween(codepoint, 0x2E80, 0x2FDF)
           || isBetween(codepoint, 0x3041, 0x31BF)
           || isBetween(codepoint, 0x31F0, 0x31FF)
           || isBetween(codepoint, 0x3400, 0x4DBF)
           || isBetween(codepoint, 0x4E00, 0x9FFF)
           || isBetween(codepoint, 0xAC00, 0xD7A3)
           || isBetween(codepoint, 0xF900, 0xFAFF)
           || isBetween(codepoint, 0x20000, 0x3FFFD);
}

bool mayBreakBetween(char32_t before, char32_t after)
{
    if (isBreakingSpace(after))
        return false;

    if (isBreakingSpace(before))
        return true;

    if (isBreakingHyphen(before))
        return !isBreakingHyphen(after) && !contains(noLineStartsWith, after);

    if (contains(noLineEndsWith, before) || contains(noLineStartsWith, after)
        || isBreakingHyphen(after))
        return false;

    return isIdeographic(before) || isIdeographic(after);
}

bool startsCodepoint(std::string_view text, int offset)
{
    return !Strings::isUtf8Continuation(text[(std::size_t) offset]);
}

int nextCodepoint(std::string_view text, int offset)
{
    ++offset;

    while (offset < (int) text.size() && !startsCodepoint(text, offset))
        ++offset;

    return offset;
}

char32_t codepointAt(std::string_view text, int offset)
{
    auto index = (std::size_t) offset;
    return Strings::decodeUtf8(text, index);
}

std::string_view bytesBetween(std::string_view text, int start, int end)
{
    return text.substr((std::size_t) start, (std::size_t) (end - start));
}

bool isLongerThanARun(std::string_view piece)
{
    if (piece.size() <= (std::size_t) maxCodepointsPerRun)
        return false;

    auto offset = 0;

    for (auto count = 0; count < maxCodepointsPerRun; ++count)
    {
        if (offset >= (int) piece.size())
            return false;

        offset = nextCodepoint(piece, offset);
    }

    return offset < (int) piece.size();
}

// About one pair in 32, picked by the pair alone, so that an edit moves only
// the run ends near it.
bool isRunEndBetween(char32_t before, char32_t after)
{
    const auto pair = (std::uint32_t) before * 31u + (std::uint32_t) after;
    const auto isPicked = (pair * 2654435761u) >> 27 == 0;

    return isPicked && before != after && !contains(noLineEndsWith, before)
           && !contains(noLineStartsWith, after);
}

int endOfRun(std::string_view piece, int start)
{
    auto before = codepointAt(piece, start);
    auto offset = nextCodepoint(piece, start);

    for (auto count = 1; count < maxCodepointsPerRun && offset < (int) piece.size();
         ++count)
    {
        const auto after = codepointAt(piece, offset);

        if (isRunEndBetween(before, after))
            break;

        before = after;
        offset = nextCodepoint(piece, offset);
    }

    return offset;
}

Vector<std::string_view> splitAtLineFeeds(std::string_view text)
{
    auto result = Vector<std::string_view> {};

    for (auto end = text.find('\n'); end != std::string_view::npos;
         end = text.find('\n'))
    {
        result.add(text.substr(0, end));
        text.remove_prefix(end + 1);
    }

    result.add(text);
    return result;
}

// The usable breaks of a breaker's answer, between the paragraph's two ends.
Vector<int> pieceOffsets(std::string_view paragraph, const Vector<int>& breaks)
{
    auto result = Vector<int> {0};

    for (auto offset: breaks)
        if (offset > result.back() && offset < (int) paragraph.size()
            && startsCodepoint(paragraph, offset))
            result.add(offset);

    result.add((int) paragraph.size());
    return result;
}

// `matches` holds for the line's leading runs only.
int runAfterLast(const auto& runs, const auto& matches)
{
    auto first = runs.first;
    auto end = runs.end;

    while (first < end)
    {
        const auto middle = first + (end - first) / 2;

        if (matches(middle))
            first = middle + 1;
        else
            end = middle;
    }

    return first;
}
} // namespace

int EditorLines::Paragraph::length() const
{
    return stops.back().offset;
}

int EditorLines::Paragraph::stopAt(int offset) const
{
    const auto after = std::upper_bound(stops.begin(),
                                        stops.end(),
                                        offset,
                                        [](int value, const Stop& stop)
                                        { return value < stop.offset; });

    return std::max(0, (int) (after - stops.begin()) - 1);
}

int EditorLines::Paragraph::runAt(int stop) const
{
    const auto next = std::upper_bound(runs.begin(),
                                       runs.end(),
                                       stop,
                                       [](int value, const Run& run)
                                       { return value < run.start; });

    return (int) (next - runs.begin()) - 1;
}

EditorLines::EditorLines(Measure measureToUse)
    : measure(std::move(measureToUse))
{
    layOutAll();
}

void EditorLines::setText(std::string newText)
{
    const auto newParagraphs = splitAtLineFeeds(newText);
    const auto oldCount = paragraphs.size();
    const auto newCount = newParagraphs.size();
    const auto shared = std::min(oldCount, newCount);

    auto same = [&](int oldIndex, int newIndex)
    { return textOf(paragraphs[oldIndex]) == newParagraphs[newIndex]; };

    auto leading = 0;
    while (leading < shared && same(leading, leading))
        ++leading;

    auto trailing = 0;
    while (trailing < shared - leading
           && same(oldCount - 1 - trailing, newCount - 1 - trailing))
        ++trailing;

    auto known = Known {};
    for (auto index = leading; index < oldCount - trailing; ++index)
        addRuns(paragraphs[index], known);

    auto result = Vector<Paragraph> {};
    result.reserve(newCount);

    for (auto index = 0; index < leading; ++index)
        result.add(std::move(paragraphs[index]));

    for (auto index = leading; index < newCount - trailing; ++index)
        result.add(layOut(newParagraphs[index], known));

    for (auto index = oldCount - trailing; index < oldCount; ++index)
        result.add(std::move(paragraphs[index]));

    paragraphs = std::move(result);
    text = std::move(newText);
    updatePositions();
}

const std::string& EditorLines::getText() const
{
    return text;
}

void EditorLines::setWrapWidth(std::optional<float> newWidth)
{
    if (wrapWidth == newWidth)
        return;

    wrapWidth = newWidth;

    for (auto& paragraph: paragraphs)
        wrap(paragraph, textOf(paragraph));

    updatePositions();
}

const std::optional<float>& EditorLines::getWrapWidth() const
{
    return wrapWidth;
}

void EditorLines::setMeasure(Measure newMeasure)
{
    measure = std::move(newMeasure);
    layOutAll();
}

void EditorLines::setLineBreaker(LineBreaker newBreaker)
{
    breaker = std::move(newBreaker);
    layOutAll();
}

Vector<int> EditorLines::defaultLineBreaks(std::string_view paragraph)
{
    auto result = Vector<int> {};

    if (paragraph.empty())
        return result;

    auto before = codepointAt(paragraph, 0);

    for (auto offset = nextCodepoint(paragraph, 0); offset < (int) paragraph.size();
         offset = nextCodepoint(paragraph, offset))
    {
        const auto after = codepointAt(paragraph, offset);

        if (mayBreakBetween(before, after))
            result.add(offset);

        before = after;
    }

    return result;
}

int EditorLines::getLineCount() const
{
    return lineCount;
}

EditorLines::Line EditorLines::getLine(int index) const
{
    const auto [paragraph, line] = lineRef(index);

    return {paragraph.start + paragraph.stops[line.start].offset,
            paragraph.start + paragraph.stops[line.end].offset,
            line.width,
            line.wrapsSoftly};
}

int EditorLines::getWidestLine() const
{
    return widestLine;
}

Vector<EditorLines::Fragment> EditorLines::getFragments(int line) const
{
    const auto runs = runsOf(line);
    auto result = Vector<Fragment> {};

    for (auto run = runs.first; run < runs.end; ++run)
        result.add(runs.fragmentOf(run));

    return result;
}

Vector<EditorLines::Fragment>
    EditorLines::getFragments(int line, float left, float right) const
{
    const auto runs = runsOf(line);
    auto result = Vector<Fragment> {};

    const auto afterLeft =
        runAfterLast(runs, [&](int run) { return runs.fragmentOf(run).x <= left; });

    for (auto run = std::max(runs.first, afterLeft - 1); run < runs.end; ++run)
    {
        const auto fragment = runs.fragmentOf(run);

        if (fragment.x > right)
            break;

        result.add(fragment);
    }

    return result;
}

std::optional<EditorLines::Fragment> EditorLines::getFragmentBefore(int line,
                                                                    int offset) const
{
    const auto runs = runsOf(line);

    const auto next = runAfterLast(
        runs, [&](int run) { return runs.fragmentOf(run).start < offset; });

    return next > runs.first ? std::optional {runs.fragmentOf(next - 1)}
                             : std::nullopt;
}

std::optional<EditorLines::Fragment> EditorLines::getFragmentAt(int line,
                                                                float x) const
{
    const auto runs = runsOf(line);

    const auto next =
        runAfterLast(runs, [&](int run) { return runs.fragmentOf(run).x <= x; });

    return next > runs.first ? std::optional {runs.fragmentOf(next - 1)}
                             : std::nullopt;
}

int EditorLines::lineAt(int offset, Affinity affinity) const
{
    offset = std::clamp(offset, 0, (int) text.size());

    const auto nextParagraph =
        std::upper_bound(paragraphs.begin(),
                         paragraphs.end(),
                         offset,
                         [](int value, const Paragraph& paragraph)
                         { return value < paragraph.start; });

    const auto& paragraph = *(nextParagraph - 1);
    const auto stop = paragraph.stopAt(offset - paragraph.start);

    const auto nextLine = std::upper_bound(paragraph.lines.begin(),
                                           paragraph.lines.end(),
                                           stop,
                                           [](int value, const WrappedLine& line)
                                           { return value < line.start; });

    const auto line = (int) (nextLine - paragraph.lines.begin()) - 1;
    const auto isAtWrap = line > 0 && paragraph.lines[line].start == stop;
    const auto takesUpper = isAtWrap && affinity == Affinity::UpperLine;

    return paragraph.firstLine + (takesUpper ? line - 1 : line);
}

std::string_view EditorLines::textOf(const Paragraph& paragraph) const
{
    return bytesBetween(text, paragraph.start, paragraph.start + paragraph.length());
}

void EditorLines::layOutAll()
{
    auto known = Known {};

    paragraphs.clear();

    for (auto paragraph: splitAtLineFeeds(text))
        paragraphs.add(layOut(paragraph, known));

    updatePositions();
}

EditorLines::Paragraph EditorLines::layOut(std::string_view paragraphText,
                                           Known& known) const
{
    auto result = Paragraph {};
    result.stops.add(Stop {});

    const auto offsets = pieceOffsets(paragraphText, breaker(paragraphText));

    auto addRun = [&](std::string_view run, bool isPartOfPiece)
    {
        auto& knownRuns = isPartOfPiece ? known.partsOfLongPieces : known.pieces;
        auto [entry, isNew] = knownRuns.try_emplace(run);
        auto& found = entry->second;

        if (isNew)
        {
            found = measureRun(run);

            if (isPartOfPiece)
                placeByCodepointWidth(run, found, known);

            found.stops = {found.measuredStops.begin(), found.measuredStops.end()};
        }

        const auto first = result.stops.size() - 1;
        const auto origin = result.stops.back();
        const auto knownOrigin = found.stops.front();

        for (const auto& stop: found.stops.subspan(1))
            result.stops.add(Stop {origin.offset + stop.offset - knownOrigin.offset,
                                   origin.x + stop.x - knownOrigin.x});

        result.runs.add(Run {first,
                             first + found.contentEnd,
                             result.stops.size() - 1,
                             found.placement});
    };

    for (auto index = 0; index + 1 < offsets.size(); ++index)
    {
        const auto piece =
            bytesBetween(paragraphText, offsets[index], offsets[index + 1]);

        if (piece.empty())
            continue;

        const auto firstStop = result.stops.size() - 1;

        if (isLongerThanARun(piece))
        {
            for (auto start = 0; start < (int) piece.size();)
            {
                const auto end = endOfRun(piece, start);
                addRun(bytesBetween(piece, start, end), true);
                start = end;
            }
        }
        else
        {
            addRun(piece, false);
        }

        auto contentEnd = result.stops.size() - 1;

        while (contentEnd > firstStop
               && isBreakingSpace(
                   codepointAt(paragraphText, result.stops[contentEnd - 1].offset)))
            --contentEnd;

        result.pieces.add(Piece {firstStop, contentEnd});
    }

    wrap(result, paragraphText);
    return result;
}

double EditorLines::widthOf(std::string_view run) const
{
    return (double) std::max(0.f, measure(run));
}

EditorLines::KnownRun EditorLines::measureRun(std::string_view run) const
{
    auto result = KnownRun {};
    auto& stops = result.measuredStops;

    stops.add(Stop {});

    while (stops.back().offset < (int) run.size())
        stops.add(Stop {nextCodepoint(run, stops.back().offset), 0.0});

    const auto last = stops.size() - 1;
    auto contentEnd = last;

    while (contentEnd > 0
           && isBreakingSpace(codepointAt(run, stops[contentEnd - 1].offset)))
        --contentEnd;

    const auto width = widthOf(run);
    auto contentWidth = contentEnd == 0 ? 0.0 : width;

    if (contentEnd > 0 && contentEnd < last)
        contentWidth =
            std::min(width, widthOf(bytesBetween(run, 0, stops[contentEnd].offset)));

    for (auto index = 1; index <= last; ++index)
        stops[index].x = index < contentEnd ? 0.0 : contentWidth;

    stops[last].x = width;
    result.contentEnd = contentEnd;
    return result;
}

// Shares each measured width out by what its codepoints measure on their own.
void EditorLines::placeByCodepointWidth(std::string_view runText,
                                        KnownRun& run,
                                        Known& known) const
{
    auto& stops = run.measuredStops;

    auto codepointWidth = [&](int index)
    {
        const auto start = stops[index].offset;
        const auto [entry, isNew] =
            known.codepointWidths.try_emplace(codepointAt(runText, start), 0.0);

        if (isNew)
            entry->second =
                widthOf(bytesBetween(runText, start, stops[index + 1].offset));

        return entry->second;
    };

    auto place = [&](int first, int last)
    {
        if (last - first < 2)
            return;

        const auto left = stops[first].x;
        const auto width = stops[last].x - left;
        auto sum = 0.0;

        for (auto index = first; index + 1 < last; ++index)
        {
            sum += codepointWidth(index);
            stops[index + 1].x = sum;
        }

        sum += codepointWidth(last - 1);

        for (auto index = first + 1; index < last; ++index)
            stops[index].x = left + (sum > 0.0 ? width * stops[index].x / sum : 0.0);
    };

    place(0, run.contentEnd);
    place(run.contentEnd, stops.size() - 1);
    run.placement = Placement::Estimated;
}

void EditorLines::measureInside(Paragraph& paragraph,
                                std::string_view paragraphText,
                                Run& run) const
{
    if (run.placement != Placement::Pending)
        return;

    auto& stops = paragraph.stops;
    const auto origin = stops[run.start];

    // A ligature or a joined emoji can be narrower than its own prefix.
    auto place = [&](int first, int last)
    {
        for (auto index = last - 1; index > first; --index)
        {
            const auto prefix =
                bytesBetween(paragraphText, origin.offset, stops[index].offset);

            stops[index].x = std::clamp(
                origin.x + widthOf(prefix), stops[first].x, stops[index + 1].x);
        }
    };

    place(run.start, run.contentEnd);
    place(run.contentEnd, run.end);
    run.placement = Placement::Measured;
}

void EditorLines::wrap(Paragraph& paragraph, std::string_view paragraphText) const
{
    const auto& stops = paragraph.stops;
    auto& lines = paragraph.lines;

    lines.clear();

    auto lineStart = 0;
    auto contentEnd = 0;

    auto widthTo = [&](int stop) { return stops[stop].x - stops[lineStart].x; };

    if (wrapWidth.has_value())
    {
        const auto limit = (double) std::max(0.f, *wrapWidth) + wrapTolerance;

        auto endLineAt = [&](int stop)
        {
            const auto width = (float) widthTo(std::max(lineStart, contentEnd));
            lines.add(WrappedLine {lineStart, stop, width, true});
            lineStart = stop;
        };

        auto lastFittingStop = [&]
        {
            const auto firstTooWide = std::upper_bound(
                stops.begin() + lineStart,
                stops.end(),
                stops[lineStart].x + limit,
                [](double value, const Stop& stop) { return value < stop.x; });

            return std::max(lineStart + 1, (int) (firstTooWide - stops.begin()) - 1);
        };

        for (const auto& piece: paragraph.pieces)
        {
            if (piece.contentEnd == piece.start)
                continue;

            if (widthTo(piece.contentEnd) > limit && lineStart < piece.start)
                endLineAt(piece.start);

            while (widthTo(piece.contentEnd) > limit
                   && lineStart + 1 < piece.contentEnd)
            {
                measureInside(paragraph,
                              paragraphText,
                              paragraph.runs[paragraph.runAt(piece.start)]);

                contentEnd = lastFittingStop();
                endLineAt(contentEnd);
            }

            contentEnd = piece.contentEnd;
        }
    }

    const auto last = stops.size() - 1;
    auto width = widthTo(last);

    if (wrapWidth.has_value())
    {
        const auto content = widthTo(std::max(lineStart, contentEnd));
        const auto available = (double) std::max(0.f, *wrapWidth);

        width = std::min(width, std::max(content, available));
    }

    lines.add(WrappedLine {lineStart, last, (float) width, false});
}

void EditorLines::updatePositions()
{
    auto start = 0;
    auto widest = -1.f;

    lineCount = 0;
    widestLine = 0;

    for (auto& paragraph: paragraphs)
    {
        paragraph.start = start;
        paragraph.firstLine = lineCount;
        start += paragraph.length() + 1;

        for (const auto& line: paragraph.lines)
        {
            if (line.width > widest)
            {
                widest = line.width;
                widestLine = lineCount;
            }

            ++lineCount;
        }
    }
}

void EditorLines::addRuns(const Paragraph& paragraph, Known& into) const
{
    const auto paragraphText = textOf(paragraph);
    const auto stops =
        std::span<const Stop> {paragraph.stops.begin(), paragraph.stops.end()};

    for (const auto& run: paragraph.runs)
    {
        const auto isPartOfPiece = run.placement == Placement::Estimated;
        auto& knownRuns = isPartOfPiece ? into.partsOfLongPieces : into.pieces;
        const auto runText = bytesBetween(
            paragraphText, stops[run.start].offset, stops[run.end].offset);

        auto [entry, isNew] = knownRuns.try_emplace(runText);

        if (!isNew)
            continue;

        auto& found = entry->second;
        found.stops = stops.subspan(run.start, run.end - run.start + 1);
        found.contentEnd = run.contentEnd - run.start;
        found.placement = run.placement;
    }
}

EditorLines::LineRef EditorLines::lineRef(int index) const
{
    index = std::clamp(index, 0, lineCount - 1);

    const auto next = std::upper_bound(paragraphs.begin(),
                                       paragraphs.end(),
                                       index,
                                       [](int value, const Paragraph& paragraph)
                                       { return value < paragraph.firstLine; });

    auto& paragraph = *(next - 1);

    return {paragraph, paragraph.lines[index - paragraph.firstLine]};
}

EditorLines::LineRuns EditorLines::runsOf(int index) const
{
    const auto [paragraph, line] = lineRef(index);
    const auto& stops = paragraph.stops;
    auto result = LineRuns {paragraph, line};

    if (line.start == line.end)
        return result;

    result.first = paragraph.runAt(line.start);
    result.end = paragraph.runAt(line.end - 1) + 1;
    result.origin = stops[line.start].x;

    const auto& firstRun = paragraph.runs[result.first];
    const auto startsWithRestOfRun = firstRun.start != line.start;

    if (startsWithRestOfRun && result.end - result.first > 1)
    {
        const auto rest = bytesBetween(
            textOf(paragraph), stops[line.start].offset, stops[firstRun.end].offset);

        result.origin = stops[firstRun.end].x - widthOf(rest);
    }

    return result;
}

EditorLines::Fragment EditorLines::LineRuns::fragmentOf(int index) const
{
    const auto& run = paragraph.runs[index];
    const auto& stops = paragraph.stops;
    const auto& startStop = stops[std::max(run.start, line.start)];
    const auto& endStop = stops[std::min(run.end, line.end)];

    return {paragraph.start + startStop.offset,
            paragraph.start + endStop.offset,
            index == first ? 0.f : (float) (startStop.x - origin)};
}
} // namespace eacp::UI
