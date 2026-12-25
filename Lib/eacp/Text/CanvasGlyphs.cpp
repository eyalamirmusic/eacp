#include "CanvasGlyphs.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>

namespace eacp::Text
{
namespace
{
struct KnotWidth
{
    // A PostScript name, or the start of one when it ends in '-'.
    std::string_view font;

    double em;
};

constexpr auto quarterEm = 0.25;

constexpr KnotWidth knotWidths[] = {
    {".SFNS-", quarterEm},
    {"SFProText-", quarterEm},
    {"SFProDisplay-", quarterEm},
    {".NewYork-", quarterEm},
    {".AppleSystemUIFontMonospaced-Regular", 80.0 / 2048},
    {".AppleSystemUIFontMonospaced-Bold", 120.0 / 2048},
    {"SFMono-Regular", 80.0 / 2048},
    {"SFMono-Bold", 120.0 / 2048},
    {".AppleSystemUIFontRounded-Regular", 79.0 / 2048},
    {".AppleSystemUIFontRounded-Bold", 121.0 / 2048},
    {"SFProRounded-Regular", 79.0 / 2048},
    {"SFProRounded-Bold", 121.0 / 2048},
    {"Helvetica", 85.0 / 2048},
    {"Helvetica-Bold", 127.0 / 2048},
    {"HelveticaNeue", 160.0 / 2048},
    {"HelveticaNeue-Italic", 164.0 / 2048},
    {"HelveticaNeue-Medium", quarterEm},
    {"HelveticaNeue-Bold", quarterEm},
    {"HelveticaNeue-BoldItalic", quarterEm},
    {"Menlo-Regular", 83.0 / 2048},
    {"Menlo-Italic", 83.0 / 2048},
    {"Menlo-Bold", 127.0 / 2048},
    {"Menlo-BoldItalic", 127.0 / 2048},
    {"Times-Roman", 38.0 / 2048},
    {"Times-Bold", 99.0 / 2048},
    {"Times-Italic", 36.0 / 2048},
    {"Times-BoldItalic", 35.0 / 2048},
    {"Geneva", 83.0 / 2048},
    {"Monaco", 76.0 / 2048},
    {"LucidaGrande", 77.0 / 2048},
    {"LucidaGrande-Bold", 99.0 / 2048},
    {"Avenir-Book", 135.0 / 2048},
    {"Avenir-BookOblique", 135.0 / 2048},
    {"Avenir-Medium", 184.0 / 2048},
    {"Avenir-Heavy", quarterEm},
};

std::optional<std::uint32_t> bigEndianAt(Span<const std::uint8_t> data,
                                         std::uint64_t offset)
{
    if (offset + 4 > (std::uint64_t) data.size())
        return std::nullopt;

    const auto* bytes = data.data() + offset;

    return ((std::uint32_t) bytes[0] << 24) | ((std::uint32_t) bytes[1] << 16)
           | ((std::uint32_t) bytes[2] << 8) | (std::uint32_t) bytes[3];
}

std::optional<int> bigEndian16At(Span<const std::uint8_t> data, int offset)
{
    if (offset + 2 > data.size())
        return std::nullopt;

    return (data[offset] << 8) | data[offset + 1];
}

std::optional<int> signedBigEndian16At(Span<const std::uint8_t> data, int offset)
{
    const auto value = bigEndian16At(data, offset);

    return value ? std::optional<int> {(std::int16_t) *value} : std::nullopt;
}

// In font units.
struct LineExtents
{
    int ascent = 0;
    int descent = 0;
    int leading = 0;
};

LineExtents typographicExtentsOf(Span<const std::uint8_t> windowsMetrics)
{
    return {signedBigEndian16At(windowsMetrics, 68).value_or(0),
            std::abs(signedBigEndian16At(windowsMetrics, 70).value_or(0)),
            signedBigEndian16At(windowsMetrics, 72).value_or(0)};
}

LineExtents clippingExtentsOf(Span<const std::uint8_t> windowsMetrics)
{
    return {bigEndian16At(windowsMetrics, 74).value_or(0),
            bigEndian16At(windowsMetrics, 76).value_or(0)};
}

bool prefersTypographicExtents(const LineMetricTables& tables)
{
    constexpr auto selectionOffset = 62;
    constexpr auto useTypoMetrics = 1 << 7;

    const auto selection =
        bigEndian16At(tables.windowsMetrics, selectionOffset).value_or(0);

    return (selection & useTypoMetrics) != 0 && tables.styleAttributes.size() > 0;
}

std::optional<LineExtents> lineExtentsOf(const LineMetricTables& tables)
{
    const auto ascent = signedBigEndian16At(tables.horizontalHeader, 4);
    const auto descent = signedBigEndian16At(tables.horizontalHeader, 6);
    const auto lineGap = signedBigEndian16At(tables.horizontalHeader, 8);

    if (!ascent || !descent || !lineGap)
        return std::nullopt;

    if (*ascent != 0 && !prefersTypographicExtents(tables))
        return LineExtents {*ascent, std::abs(*descent), *lineGap};

    const auto typographic = typographicExtentsOf(tables.windowsMetrics);

    return typographic.ascent != 0 ? typographic
                                   : clippingExtentsOf(tables.windowsMetrics);
}

struct InkBounds
{
    void include(const Canvas::Point& point)
    {
        left = std::min(left, point.x);
        bottom = std::min(bottom, point.y);
        right = std::max(right, point.x);
        top = std::max(top, point.y);
    }

    bool isEmpty() const { return right <= left || top <= bottom; }
    double longestSide() const { return std::max(right - left, top - bottom); }

    double left = std::numeric_limits<double>::max();
    double bottom = std::numeric_limits<double>::max();
    double right = std::numeric_limits<double>::lowest();
    double top = std::numeric_limits<double>::lowest();
};

Canvas::GlyphStyle inkedStyle(const Canvas::GlyphStyle& style, double ink)
{
    auto inked = style;
    inked.smoothingLevel = Canvas::smoothingLevelOf(ink, ink, ink);

    return inked;
}

struct OutlinePoint
{
    Canvas::Point position;
    bool isQuadControl = false;

    // Midway between the quad controls either side of it, as TrueType leaves
    // out of its outlines.
    bool isImplied = false;
};

struct OutlineContour
{
    const OutlinePoint& pointAfter(int index) const
    {
        return points[(index + 1) % points.size()];
    }

    const OutlinePoint& pointBefore(int index) const
    {
        return points[(index + points.size() - 1) % points.size()];
    }

    Canvas::Point middleOfNeighbours(int index) const
    {
        const auto& before = pointBefore(index).position;
        const auto& after = pointAfter(index).position;

        return {(before.x + after.x) / 2.0, (before.y + after.y) / 2.0};
    }

    // The segments joining the points, from the first point round to it again.
    Vector<Canvas::Verb> verbs;

    Vector<OutlinePoint> points;
};

double distanceBetween(const Canvas::Point& a, const Canvas::Point& b)
{
    return std::hypot(b.x - a.x, b.y - a.y);
}

// The step of FreeType's coordinates, in outline units.
constexpr auto outlineStep = 1.0 / 64.0;

double snappedToStep(double value)
{
    return std::round(value / outlineStep) * outlineStep;
}

bool isSamePoint(const Canvas::Point& a, const Canvas::Point& b)
{
    return distanceBetween(a, b) < outlineStep;
}

int pointCountOf(Canvas::Verb verb)
{
    switch (verb)
    {
        case Canvas::Verb::move:
        case Canvas::Verb::line:
            return 1;
        case Canvas::Verb::quad:
            return 2;
        case Canvas::Verb::cubic:
            return 3;
        case Canvas::Verb::close:
            return 0;
    }

    return 0;
}

void markImpliedPoints(OutlineContour& contour)
{
    for (auto index = 0; index < contour.points.size(); ++index)
    {
        auto& point = contour.points[index];

        point.isImplied =
            !point.isQuadControl && contour.pointBefore(index).isQuadControl
            && contour.pointAfter(index).isQuadControl
            && isSamePoint(point.position, contour.middleOfNeighbours(index));
    }
}

Vector<OutlineContour> outlineContoursOf(const Canvas::Path& path)
{
    auto contours = Vector<OutlineContour> {};

    for (const auto& element: path.getElements())
    {
        if (element.verb == Canvas::Verb::close)
            continue;

        if (element.verb == Canvas::Verb::move)
            contours.add(OutlineContour {});
        else
            contours.back().verbs.add(element.verb);

        const auto startsWithControl = element.verb == Canvas::Verb::quad;

        for (auto index = 0; index < pointCountOf(element.verb); ++index)
            contours.back().points.add(
                OutlinePoint {element.points[(std::size_t) index],
                              startsWithControl && index == 0});
    }

    for (auto& contour: contours)
    {
        auto& points = contour.points;

        if (points.size() > 1
            && isSamePoint(points.front().position, points.back().position))
            points.pop_back();

        markImpliedPoints(contour);
    }

    return contours;
}

Canvas::Path pathOf(const Vector<OutlineContour>& contours)
{
    auto path = Canvas::Path {};

    for (const auto& contour: contours)
    {
        auto next = 0;

        const auto take = [&]
        { return contour.points[next++ % contour.points.size()].position; };

        path.moveTo(take());

        for (const auto verb: contour.verbs)
        {
            auto taken = std::array<Canvas::Point, 3> {};

            for (auto index = 0; index < pointCountOf(verb); ++index)
                taken[(std::size_t) index] = take();

            if (verb == Canvas::Verb::line)
                path.lineTo(taken[0]);
            else if (verb == Canvas::Verb::quad)
                path.quadTo(taken[0], taken[1]);
            else
                path.cubicTo(taken[0], taken[1], taken[2]);
        }

        path.close();
    }

    return path;
}

// Positive when outer contours run anticlockwise.
double signedAreaOf(const Vector<OutlineContour>& contours)
{
    auto doubled = 0.0;

    for (const auto& contour: contours)
        for (auto index = 0; index < contour.points.size(); ++index)
        {
            const auto& from = contour.points[index].position;
            const auto& to = contour.pointAfter(index).position;

            doubled += (to.y - from.y) * (to.x + from.x);
        }

    return doubled / 2.0;
}

struct OutlineEdge
{
    OutlineEdge() = default;

    OutlineEdge(const Canvas::Point& from, const Canvas::Point& to)
        : length(distanceBetween(from, to))
        , direction((to.x - from.x) / length, (to.y - from.y) / length)
    {
    }

    double length = 0.0;
    Canvas::Point direction;
};

// How far FT_Outline_EmboldenXY moves a point between these edges along x, on
// top of `halfStrength`. `winding` is 1 for anticlockwise outlines and -1 for
// clockwise ones.
double emboldeningShift(const OutlineEdge& in,
                        const OutlineEdge& out,
                        double halfStrength,
                        double winding)
{
    constexpr auto cosineOfSharpestTurn = -0.9375;

    const auto cosine =
        in.direction.x * out.direction.x + in.direction.y * out.direction.y;

    if (cosine <= cosineOfSharpestTurn)
        return 0.0;

    const auto sine =
        winding
        * (out.direction.x * in.direction.y - out.direction.y * in.direction.x);
    const auto bisector = winding * (in.direction.y + out.direction.y);
    const auto shorterLength = std::min(in.length, out.length);

    if (halfStrength * sine <= shorterLength * (1.0 + cosine))
        return bisector * halfStrength / (1.0 + cosine);

    return bisector * shorterLength / sine;
}

double emboldenedX(const Vector<Canvas::Point>& points,
                   int index,
                   double halfStrength,
                   double winding)
{
    const auto count = points.size();
    const auto& point = points[index];
    auto in = OutlineEdge {};
    auto out = OutlineEdge {};

    for (auto offset = 1; offset < count && in.length == 0.0; ++offset)
        if (const auto& before = points[(index + count - offset) % count];
            !isSamePoint(before, point))
            in = {before, point};

    for (auto offset = 1; offset < count && out.length == 0.0; ++offset)
        if (const auto& after = points[(index + offset) % count];
            !isSamePoint(after, point))
            out = {point, after};

    if (in.length == 0.0 || out.length == 0.0)
        return point.x;

    return point.x + halfStrength
           + snappedToStep(emboldeningShift(in, out, halfStrength, winding));
}

void embolden(OutlineContour& contour, double halfStrength, double winding)
{
    auto original = Vector<Canvas::Point> {};

    for (const auto& point: contour.points)
        if (!point.isImplied)
            original.add(point.position);

    auto next = 0;

    for (auto& point: contour.points)
        if (!point.isImplied)
            point.position.x = emboldenedX(original, next++, halfStrength, winding);

    for (auto index = 0; index < contour.points.size(); ++index)
        if (contour.points[index].isImplied)
            contour.points[index].position = contour.middleOfNeighbours(index);
}

// As FT_Outline_EmboldenXY with a strength along x alone: stems widen to the
// right and heights stay.
void embolden(Vector<OutlineContour>& contours)
{
    const auto area = signedAreaOf(contours);

    if (area == 0.0)
        return;

    const auto winding = area > 0.0 ? 1.0 : -1.0;
    const auto strengthInSteps = syntheticBoldRatio * canvasOutlineEm / outlineStep;
    const auto halfStrength = std::floor(strengthInSteps / 2.0) * outlineStep;

    for (auto& contour: contours)
        embolden(contour, halfStrength, winding);
}

void shear(Vector<OutlineContour>& contours)
{
    const auto lean =
        std::tan((double) syntheticItalicAngle * std::numbers::pi / 180.0);

    for (auto& contour: contours)
        for (auto& point: contour.points)
            point.position.x += snappedToStep(lean * point.position.y);
}
} // namespace

double canvasKnotWidthOf(std::string_view postScriptName)
{
    for (const auto& known: knotWidths)
        if (postScriptName == known.font
            || (known.font.ends_with('-') && postScriptName.starts_with(known.font)))
            return known.em;

    return Canvas::defaultKnotWidth;
}

Canvas::GlyphFit canvasFitOf(Span<const std::uint8_t> metaTable)
{
    constexpr auto countOffset = 12;
    constexpr auto recordsOffset = 16;
    constexpr auto recordSize = 12;
    constexpr auto secondFitVersion = 2u;

    const auto count = bigEndianAt(metaTable, countOffset).value_or(0);

    for (auto index = std::uint64_t {0}; index < count; ++index)
    {
        const auto record = recordsOffset + index * recordSize;
        const auto tag = bigEndianAt(metaTable, record);
        const auto dataOffset = bigEndianAt(metaTable, record + 4);
        const auto dataLength = bigEndianAt(metaTable, record + 8);

        if (!tag || !dataOffset || !dataLength)
            break;

        if (*tag == sfntTag('a', 'p', 'p', 'l') && *dataLength >= 4
            && bigEndianAt(metaTable, *dataOffset) == secondFitVersion)
            return Canvas::GlyphFit::second;
    }

    return Canvas::GlyphFit::first;
}

FontMetrics withCanvasLineMetrics(const FontMetrics& platform,
                                  const LineMetricTables& tables,
                                  float pixelSize)
{
    constexpr auto unitsPerEmOffset = 18;

    const auto unitsPerEm =
        bigEndian16At(tables.fontHeader, unitsPerEmOffset).value_or(0);
    const auto extents = lineExtentsOf(tables);

    if (unitsPerEm == 0 || !extents)
        return platform;

    const auto perUnit = pixelSize / (float) unitsPerEm;

    auto result = platform;
    result.ascent = (float) extents->ascent * perUnit;
    result.descent = (float) extents->descent * perUnit;
    result.leading = (float) extents->leading * perUnit;

    return result;
}

Canvas::GlyphStyle canvasStyleOf(double pixelSize,
                                 const std::optional<Canvas::GlyphZones>& zones)
{
    auto style = Canvas::GlyphStyle {};
    style.size = pixelSize;
    style.outlineEm = canvasOutlineEm;
    style.smoothing = true;
    style.zones = zones;

    return style;
}

Canvas::Path withSyntheticStyles(const Canvas::Path& outline,
                                 const SyntheticStyles& styles)
{
    if (!styles.bold && !styles.italic)
        return outline;

    auto contours = outlineContoursOf(outline);

    if (styles.italic)
        shear(contours);

    if (styles.bold)
        embolden(contours);

    return pathOf(contours);
}

void fillCanvasMask(GlyphBitmap& bitmap,
                    const Canvas::Path& outline,
                    const Canvas::GlyphStyle& style,
                    const Canvas::Point& pen,
                    double ink)
{
    auto mask = Canvas::rasterizeGlyph(
        outline, inkedStyle(style, ink), pen, bitmap.width, bitmap.height);
    bitmap.pixels = std::move(mask.pixels);
}

bool drawCanvasMask(GlyphBitmap& bitmap,
                    const Canvas::Path& outline,
                    const Canvas::GlyphStyle& style,
                    const RasterRequest& request)
{
    constexpr auto border = 1;

    if (!isCanvasMaskSide(style.size))
        return true;

    const auto ink = inkOf(request.tone);
    const auto shift = (double) std::clamp(request.subpixelX, 0.f, 1.f);
    const auto origin = Canvas::glyphOrigin({shift, 0.0}, style.size);
    auto bounds = InkBounds {};

    for (const auto& contour:
         Canvas::glyphContours(outline, inkedStyle(style, ink), origin))
        for (const auto& point: contour)
            bounds.include(point);

    if (bounds.isEmpty())
        return false;

    if (!isCanvasMaskSide(bounds.longestSide()))
        return true;

    const auto left = (int) std::floor(bounds.left) - border;
    const auto bottom = (int) std::floor(bounds.bottom) - border;
    const auto right = (int) std::ceil(bounds.right) + border;
    const auto top = (int) std::ceil(bounds.top) + border;

    bitmap.width = right - left;
    bitmap.height = top - bottom;
    bitmap.bearingX = (float) left;
    bitmap.bearingY = (float) top;

    const auto pen = Canvas::Point {shift - left, (double) -bottom};
    fillCanvasMask(bitmap, outline, style, pen, ink);

    return true;
}
} // namespace eacp::Text
