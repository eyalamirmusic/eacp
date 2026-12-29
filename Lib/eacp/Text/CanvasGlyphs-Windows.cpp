#include "CanvasGlyphs-Windows.h"

#include <eacp/Core/Utils/Strings.h>

#include <d2d1.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>

namespace eacp::Text::WindowsText
{
namespace
{
using Microsoft::WRL::ComPtr;

Canvas::Point windowsPointOf(const D2D1_POINT_2F& point)
{
    return {(double) point.x, -(double) point.y};
}

// The control point of the quadratic curve DirectWrite raised this cubic from,
// if any.
std::optional<Canvas::Point> windowsQuadControlOf(const Canvas::Point& start,
                                                  const Canvas::Point& control1,
                                                  const Canvas::Point& control2,
                                                  const Canvas::Point& end)
{
    constexpr auto toleranceInOutlineUnits = 0.01;

    const auto extended = [](const Canvas::Point& from, const Canvas::Point& through)
    {
        return Canvas::Point {(3.0 * through.x - from.x) / 2.0,
                              (3.0 * through.y - from.y) / 2.0};
    };

    const auto fromStart = extended(start, control1);
    const auto fromEnd = extended(end, control2);

    if (std::abs(fromStart.x - fromEnd.x) > toleranceInOutlineUnits
        || std::abs(fromStart.y - fromEnd.y) > toleranceInOutlineUnits)
        return std::nullopt;

    return Canvas::Point {(fromStart.x + fromEnd.x) / 2.0,
                          (fromStart.y + fromEnd.y) / 2.0};
}

// Lives on the stack for one GetGlyphRunOutline; its reference counting is
// inert.
class WindowsOutlineSink final : public IDWriteGeometrySink
{
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,
                                             void** object) noexcept override
    {
        if (id == __uuidof(IUnknown) || id == __uuidof(IDWriteGeometrySink))
        {
            *object = this;
            return S_OK;
        }

        *object = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() noexcept override { return 1; }
    ULONG STDMETHODCALLTYPE Release() noexcept override { return 1; }

    void STDMETHODCALLTYPE SetFillMode(D2D1_FILL_MODE) noexcept override {}
    void STDMETHODCALLTYPE SetSegmentFlags(D2D1_PATH_SEGMENT) noexcept override {}

    void STDMETHODCALLTYPE BeginFigure(D2D1_POINT_2F start,
                                       D2D1_FIGURE_BEGIN) noexcept override
    {
        current = windowsPointOf(start);
        path.moveTo(current);
    }

    void STDMETHODCALLTYPE AddLines(const D2D1_POINT_2F* points,
                                    UINT32 count) noexcept override
    {
        for (const auto& point: Span<const D2D1_POINT_2F> {points, (int) count})
        {
            current = windowsPointOf(point);
            path.lineTo(current);
        }
    }

    void STDMETHODCALLTYPE AddBeziers(const D2D1_BEZIER_SEGMENT* curves,
                                      UINT32 count) noexcept override
    {
        for (const auto& curve:
             Span<const D2D1_BEZIER_SEGMENT> {curves, (int) count})
            addCurve(windowsPointOf(curve.point1),
                     windowsPointOf(curve.point2),
                     windowsPointOf(curve.point3));
    }

    void STDMETHODCALLTYPE EndFigure(D2D1_FIGURE_END) noexcept override
    {
        path.close();
    }

    HRESULT STDMETHODCALLTYPE Close() noexcept override { return S_OK; }

    Canvas::Path path;

private:
    void addCurve(const Canvas::Point& control1,
                  const Canvas::Point& control2,
                  const Canvas::Point& end)
    {
        if (const auto control =
                windowsQuadControlOf(current, control1, control2, end))
            path.quadTo(*control, end);
        else
            path.cubicTo(control1, control2, end);

        current = end;
    }

    Canvas::Point current;
};

// A font and the place on its axes, which are empty when it has none.
struct WindowsFontInstance
{
    ComPtr<IDWriteFontResource> resource;
    Vector<DWRITE_FONT_AXIS_VALUE> axes;
};

std::optional<WindowsFontInstance> windowsInstanceOf(IDWriteFontFace* face)
{
    auto source = ComPtr<IDWriteFontFace5> {};
    auto instance = WindowsFontInstance {};

    if (FAILED(face->QueryInterface(IID_PPV_ARGS(source.GetAddressOf())))
        || FAILED(source->GetFontResource(instance.resource.GetAddressOf())))
        return std::nullopt;

    if (!source->HasVariations())
        return instance;

    instance.axes.resize((int) source->GetFontAxisValueCount());

    if (FAILED(source->GetFontAxisValues(instance.axes.data(),
                                         (UINT32) instance.axes.size())))
        return std::nullopt;

    return instance;
}

// False when the font has no such axis.
bool windowsPinOpticalSize(WindowsFontInstance& instance, float pointSize)
{
    auto& axes = instance.axes;
    auto ranges =
        Vector<DWRITE_FONT_AXIS_RANGE>((int) instance.resource->GetFontAxisCount());

    if (FAILED(instance.resource->GetFontAxisRanges(ranges.data(),
                                                    (UINT32) ranges.size())))
        return false;

    const auto isOpticalSize = [](const auto& axis)
    { return axis.axisTag == DWRITE_FONT_AXIS_TAG_OPTICAL_SIZE; };

    const auto axis = std::find_if(axes.begin(), axes.end(), isOpticalSize);
    const auto range = std::find_if(ranges.begin(), ranges.end(), isOpticalSize);

    if (axis == axes.end() || range == ranges.end())
        return false;

    // The smallest for a NaN, which std::clamp would pass on.
    axis->value = std::min(std::max(range->minValue, pointSize), range->maxValue);

    return true;
}

// Null when it cannot be made.
ComPtr<IDWriteFontFace> windowsWithoutSimulations(IDWriteFontFace* face)
{
    const auto instance = windowsInstanceOf(face);
    auto plain = ComPtr<IDWriteFontFace5> {};

    if (!instance
        || FAILED(instance->resource->CreateFontFace(DWRITE_FONT_SIMULATIONS_NONE,
                                                     instance->axes.data(),
                                                     (UINT32) instance->axes.size(),
                                                     plain.GetAddressOf())))
        return {};

    return plain;
}

// Null when it cannot be made.
ComPtr<IDWriteFontCollection>
    windowsCollectionOf(IDWriteFontFaceReference* reference)
{
    auto factory = ComPtr<IDWriteFactory6> {};
    auto builder = ComPtr<IDWriteFontSetBuilder> {};
    auto fonts = ComPtr<IDWriteFontSet> {};
    auto collection = ComPtr<IDWriteFontCollection2> {};

    if (FAILED(DWriteCreateFactory(
            DWRITE_FACTORY_TYPE_SHARED,
            __uuidof(IDWriteFactory6),
            reinterpret_cast<IUnknown**>(factory.GetAddressOf())))
        || FAILED(static_cast<IDWriteFactory3*>(factory.Get())
                      ->CreateFontSetBuilder(builder.GetAddressOf()))
        || FAILED(builder->AddFontFaceReference(reference))
        || FAILED(builder->CreateFontSet(fonts.GetAddressOf()))
        || FAILED(factory->CreateFontCollectionFromFontSet(
            fonts.Get(),
            DWRITE_FONT_FAMILY_MODEL_TYPOGRAPHIC,
            collection.GetAddressOf())))
        return {};

    return collection;
}

// Empty when the collection has none.
std::wstring windowsFirstFamilyOf(IDWriteFontCollection* collection)
{
    auto family = ComPtr<IDWriteFontFamily> {};
    auto names = ComPtr<IDWriteLocalizedStrings> {};
    auto length = UINT32 {};

    if (collection->GetFontFamilyCount() == 0
        || FAILED(collection->GetFontFamily(0, family.GetAddressOf()))
        || FAILED(family->GetFamilyNames(names.GetAddressOf()))
        || FAILED(names->GetStringLength(0, &length)))
        return {};

    auto name = std::wstring(length, L'\0');

    if (FAILED(names->GetString(0, name.data(), length + 1)))
        return {};

    return name;
}

// Carries any bold and oblique simulations of the face.
Canvas::Path windowsPathOf(IDWriteFontFace* face, std::uint16_t glyph)
{
    auto sink = WindowsOutlineSink {};

    if (FAILED(face->GetGlyphRunOutline((float) canvasOutlineEm,
                                        &glyph,
                                        nullptr,
                                        nullptr,
                                        1,
                                        FALSE,
                                        FALSE,
                                        &sink)))
        return {};

    return sink.path;
}

std::optional<double> windowsOutlineTopOf(IDWriteFontFace* face, char32_t character)
{
    const auto codepoint = (UINT32) character;
    auto glyph = UINT16 {};

    if (FAILED(face->GetGlyphIndices(&codepoint, 1, &glyph)) || glyph == 0)
        return std::nullopt;

    auto top = std::optional<double> {};

    for (const auto& contour: Canvas::flatten(windowsPathOf(face, glyph)))
        for (const auto& point: contour)
            top = std::max(top.value_or(point.y), point.y);

    return top;
}

// The face must outlive it.
class WindowsFontTable
{
public:
    WindowsFontTable(IDWriteFontFace* faceToUse, std::uint32_t tag)
        : face(faceToUse)
    {
        const auto isFound = SUCCEEDED(face->TryGetFontTable(
            _byteswap_ulong(tag), &data, &size, &context, &exists));

        exists = isFound && exists;
    }

    ~WindowsFontTable()
    {
        if (exists)
            face->ReleaseFontTable(context);
    }

    WindowsFontTable(const WindowsFontTable&) = delete;
    WindowsFontTable& operator=(const WindowsFontTable&) = delete;

    // Empty when the font has no such table.
    Span<const std::uint8_t> bytes() const
    {
        if (!exists)
            return {};

        return {(const std::uint8_t*) data, (int) size};
    }

private:
    IDWriteFontFace* face = nullptr;
    const void* data = nullptr;
    void* context = nullptr;
    UINT32 size = 0;
    BOOL exists = FALSE;
};

Canvas::GlyphFit windowsFitOf(IDWriteFontFace* face)
{
    return canvasFitOf(WindowsFontTable {face, canvasFitTable}.bytes());
}

std::string windowsPostScriptNameOf(IDWriteFontFace* face)
{
    auto named = ComPtr<IDWriteFontFace3> {};
    auto names = ComPtr<IDWriteLocalizedStrings> {};
    auto exists = BOOL {};
    auto length = UINT32 {};

    if (FAILED(face->QueryInterface(IID_PPV_ARGS(named.GetAddressOf())))
        || FAILED(named->GetInformationalStrings(
            DWRITE_INFORMATIONAL_STRING_POSTSCRIPT_NAME,
            names.GetAddressOf(),
            &exists))
        || !exists || FAILED(names->GetStringLength(0, &length)))
        return {};

    auto name = std::wstring(length, L'\0');

    if (FAILED(names->GetString(0, name.data(), length + 1)))
        return {};

    return Strings::narrow(name);
}

std::optional<Canvas::GlyphZones> windowsZonesOf(IDWriteFontFace* face)
{
    auto boxed = ComPtr<IDWriteFontFace1> {};

    if (FAILED(face->QueryInterface(IID_PPV_ARGS(boxed.GetAddressOf()))))
        return std::nullopt;

    auto metrics = DWRITE_FONT_METRICS1 {};
    boxed->GetMetrics(&metrics);

    const auto xHeightTop = windowsOutlineTopOf(face, U'o');
    const auto capTop = windowsOutlineTopOf(face, U'X');

    if (!xHeightTop || !capTop || metrics.designUnitsPerEm == 0)
        return std::nullopt;

    auto zones = Canvas::GlyphZones {};
    zones.xHeightTop = *xHeightTop;
    zones.capTop = *capTop;
    zones.fontTop = (double) metrics.glyphBoxTop * canvasOutlineEm
                    / (double) metrics.designUnitsPerEm;
    zones.fit = windowsFitOf(face);
    zones.knotWidth = canvasKnotWidthOf(windowsPostScriptNameOf(face));

    return zones;
}

bool windowsIsColourFont(IDWriteFontFace* face)
{
    auto coloured = ComPtr<IDWriteFontFace2> {};

    return SUCCEEDED(face->QueryInterface(IID_PPV_ARGS(coloured.GetAddressOf())))
           && coloured->IsColorFont();
}
} // namespace

WindowsLayoutFace windowsAtOpticalSize(const WindowsLayoutFace& source,
                                       float pointSize)
{
    if (!source.face)
        return source;

    auto instance = windowsInstanceOf(source.face.Get());

    if (!instance || !windowsPinOpticalSize(*instance, pointSize))
        return source;

    auto reference = ComPtr<IDWriteFontFaceReference1> {};
    auto face = ComPtr<IDWriteFontFace5> {};

    if (FAILED(instance->resource->CreateFontFaceReference(
            source.face->GetSimulations(),
            instance->axes.data(),
            (UINT32) instance->axes.size(),
            reference.GetAddressOf()))
        || FAILED(reference->CreateFontFace(face.GetAddressOf())))
        return source;

    auto pinned = WindowsLayoutFace {};
    pinned.face = face;
    pinned.collection = windowsCollectionOf(reference.Get());

    if (pinned.collection)
        pinned.family = windowsFirstFamilyOf(pinned.collection.Get());

    return pinned.family.empty() ? source : pinned;
}

FontMetrics windowsCanvasMetricsOf(const WindowsCanvasFace& face,
                                   const FontMetrics& platform)
{
    const auto fontHeader = WindowsFontTable {face.face, fontHeaderTable};
    const auto horizontalHeader =
        WindowsFontTable {face.face, horizontalHeaderTable};
    const auto windowsMetrics = WindowsFontTable {face.face, windowsMetricsTable};
    const auto styleAttributes = WindowsFontTable {face.face, styleAttributesTable};

    return withCanvasLineMetrics(platform,
                                 {fontHeader.bytes(),
                                  horizontalHeader.bytes(),
                                  windowsMetrics.bytes(),
                                  styleAttributes.bytes()},
                                 face.pixelSize);
}

const WindowsCanvasGlyphs::StyledFace&
    WindowsCanvasGlyphs::styledFaceOf(const WindowsCanvasFace& face)
{
    const auto key = std::pair {face.face, face.pixelSize};
    const auto found = styledFaces.find(key);

    if (found != styledFaces.end())
        return found->second;

    auto styled = StyledFace {};
    styled.face = face.face;
    styled.outlines = face.face;
    styled.isColour = windowsIsColourFont(face.face);

    const auto simulations = face.face->GetSimulations();
    const auto isBold = (simulations & DWRITE_FONT_SIMULATIONS_BOLD) != 0;
    const auto isSheared = (simulations & DWRITE_FONT_SIMULATIONS_OBLIQUE) != 0;

    if (isBold || isSheared)
        if (const auto plain = windowsWithoutSimulations(face.face))
        {
            styled.outlines = plain;
            styled.synthetic = {.bold = isBold, .italic = isSheared};
        }

    if (!styled.isColour)
    {
        const auto zones =
            isSheared ? std::nullopt : windowsZonesOf(styled.outlines.Get());

        styled.style = canvasStyleOf(face.pixelSize, zones);
    }

    return styledFaces.emplace(key, styled).first->second;
}

bool WindowsCanvasGlyphs::draw(GlyphBitmap& bitmap,
                               const WindowsCanvasFace& face,
                               std::uint16_t glyph,
                               const RasterRequest& request)
{
    const auto& styled = styledFaceOf(face);

    if (styled.isColour)
        return false;

    const auto outline = withSyntheticStyles(
        windowsPathOf(styled.outlines.Get(), glyph), styled.synthetic);

    return drawCanvasMask(bitmap, outline, styled.style, request);
}
} // namespace eacp::Text::WindowsText
