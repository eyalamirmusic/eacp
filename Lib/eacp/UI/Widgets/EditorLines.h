#pragma once

#include <eacp/Core/Utils/Common.h>

#include <span>
#include <unordered_map>

namespace eacp::UI
{
// A text wrapped into lines. Offsets are UTF-8 bytes into the whole text; one
// out of range is clamped, and one inside a codepoint moves to its start.
class EditorLines
{
public:
    using Measure = std::function<float(std::string_view)>;

    // Ascending byte offsets where a line may start, in a text without LFs.
    using LineBreaker = std::function<Vector<int>(std::string_view)>;

    // Which line holds an offset that ends one line and starts the next.
    enum class Affinity
    {
        UpperLine,
        LowerLine
    };

    struct Line
    {
        int start = 0;

        // Past any trailing spaces, before the LF.
        int end = 0;

        // Without the trailing spaces that hang past the wrap width.
        float width = 0.f;

        // The next line continues the same paragraph.
        bool wrapsSoftly = false;
    };

    // Text measured as one string. Drawn as one, at x from the line's start, it
    // meets the next.
    struct Fragment
    {
        int start = 0;
        int end = 0;
        float x = 0.f;
    };

    explicit EditorLines(Measure measureToUse = [](std::string_view)
                         { return 0.f; });

    // Lays out again only the paragraphs that differ.
    void setText(std::string newText);
    const std::string& getText() const;

    // Unset, the default, only an LF ends a line. Measures only words too wide
    // for a line.
    void setWrapWidth(std::optional<float> newWidth);
    const std::optional<float>& getWrapWidth() const;

    // Call again when the font behind it changes.
    void setMeasure(Measure newMeasure);

    void setLineBreaker(LineBreaker newBreaker);

    // After whitespace and hyphens, and on both sides of a CJK ideograph.
    static Vector<int> defaultLineBreaks(std::string_view paragraph);

    // At least one.
    int getLineCount() const;

    Line getLine(int index) const;
    int getWidestLine() const;

    // In order, covering the line; none for an empty one.
    Vector<Fragment> getFragments(int line) const;

    // Those that reach between two x from the line's start.
    Vector<Fragment> getFragments(int line, float left, float right) const;

    // The last to start before the offset; none at the line's start.
    std::optional<Fragment> getFragmentBefore(int line, int offset) const;

    // The last to start at x or before it.
    std::optional<Fragment> getFragmentAt(int line, float x) const;

    int lineAt(int offset, Affinity affinity = Affinity::LowerLine) const;

private:
    // Where a codepoint starts, or the last one ends.
    struct Stop
    {
        int offset = 0;
        double x = 0.0;
    };

    // What lies between two breaks, as indexes of stops.
    struct Piece
    {
        int start = 0;
        int contentEnd = 0;
    };

    // How the stops inside a run got their x.
    enum class Placement
    {
        Pending,
        Measured,
        Estimated
    };

    // Text measured as a whole: a piece, or a part of a very long one. The x of
    // its start, content end and end is always measured.
    struct Run
    {
        int start = 0;
        int contentEnd = 0;
        int end = 0;
        Placement placement = Placement::Pending;
    };

    struct WrappedLine
    {
        int start = 0;
        int end = 0;
        float width = 0.f;
        bool wrapsSoftly = false;
    };

    // Everything but start and firstLine is relative to the paragraph.
    struct Paragraph
    {
        int length() const;
        int stopAt(int offset) const;
        int runAt(int stop) const;

        int start = 0;
        int firstLine = 0;

        Vector<Stop> stops;
        Vector<Run> runs;
        Vector<Piece> pieces;
        Vector<WrappedLine> lines;
    };

    struct LineRef
    {
        const Paragraph& paragraph;
        const WrappedLine& line;
    };

    // One fragment for each run a line takes text from.
    struct LineRuns
    {
        Fragment fragmentOf(int run) const;

        const Paragraph& paragraph;
        const WrappedLine& line;
        int first = 0;
        int end = 0;

        // The x among the stops from which every run but the first is placed.
        double origin = 0.0;
    };

    // Its stops are measuredStops, or belong to a paragraph.
    struct KnownRun
    {
        Vector<Stop> measuredStops;
        std::span<const Stop> stops;
        int contentEnd = 0;
        Placement placement = Placement::Pending;
    };

    using KnownRuns = std::unordered_map<std::string_view, KnownRun>;

    struct Known
    {
        KnownRuns pieces;
        KnownRuns partsOfLongPieces;
        std::unordered_map<char32_t, double> codepointWidths;
    };

    std::string_view textOf(const Paragraph& paragraph) const;

    void layOutAll();
    Paragraph layOut(std::string_view paragraphText, Known& known) const;
    double widthOf(std::string_view run) const;
    KnownRun measureRun(std::string_view run) const;
    void placeByCodepointWidth(std::string_view text,
                               KnownRun& run,
                               Known& known) const;
    void measureInside(Paragraph& paragraph,
                       std::string_view paragraphText,
                       Run& run) const;
    void wrap(Paragraph& paragraph, std::string_view paragraphText) const;
    void updatePositions();

    void addRuns(const Paragraph& paragraph, Known& into) const;

    LineRef lineRef(int index) const;
    LineRuns runsOf(int line) const;

    Measure measure;
    LineBreaker breaker = defaultLineBreaks;
    std::optional<float> wrapWidth;

    std::string text;
    Vector<Paragraph> paragraphs;
    int lineCount = 0;
    int widestLine = 0;
};
} // namespace eacp::UI
