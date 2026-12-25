#include "CanvasGlyphs-Linux.h"

#include <freetype/ftbbox.h>
#include <freetype/ftoutln.h>
#include <freetype/ftsizes.h>
#include <freetype/tttables.h>

#include <cmath>
#include <optional>

namespace eacp::Text::LinuxText
{
namespace
{
constexpr auto linuxUnitsPerPixel = 64.0;

class LinuxActiveSize
{
public:
    LinuxActiveSize(FT_Face face, FT_Size size)
        : previous(face->size)
    {
        FT_Activate_Size(size);
    }

    ~LinuxActiveSize() { FT_Activate_Size(previous); }

    LinuxActiveSize(const LinuxActiveSize&) = delete;
    LinuxActiveSize& operator=(const LinuxActiveSize&) = delete;

private:
    FT_Size previous;
};

FT_Size linuxMakeOutlineSize(FT_Face face)
{
    FT_Size size = nullptr;

    if (!FT_IS_SCALABLE(face) || FT_New_Size(face, &size) != 0)
        return nullptr;

    const auto active = LinuxActiveSize {face, size};
    const auto em = (FT_F26Dot6) (canvasOutlineEm * linuxUnitsPerPixel);

    if (FT_Set_Char_Size(face, em, em, 72, 72) != 0)
        return nullptr;

    return size;
}

FT_Outline* linuxLoadOutline(FT_Face face, std::uint32_t glyph)
{
    if (FT_Load_Glyph(face, glyph, FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP) != 0
        || face->glyph->format != FT_GLYPH_FORMAT_OUTLINE
        || face->glyph->outline.n_points <= 0)
        return nullptr;

    return &face->glyph->outline;
}

std::optional<double> linuxOutlineTopOf(FT_Face face, const char* glyphName)
{
    const auto glyph = FT_Get_Name_Index(face, glyphName);

    if (glyph == 0)
        return std::nullopt;

    auto* outline = linuxLoadOutline(face, glyph);
    auto bounds = FT_BBox {};

    if (outline == nullptr || FT_Outline_Get_BBox(outline, &bounds) != 0)
        return std::nullopt;

    return (double) bounds.yMax / linuxUnitsPerPixel;
}

// Empty when the font has no such table.
Vector<std::uint8_t> linuxTableOf(FT_Face face, std::uint32_t tag)
{
    auto length = FT_ULong {0};

    if (FT_Load_Sfnt_Table(face, tag, 0, nullptr, &length) != 0 || length == 0)
        return {};

    auto table = Vector<std::uint8_t>((int) length);

    if (FT_Load_Sfnt_Table(face, tag, 0, table.data(), &length) != 0)
        return {};

    return table;
}

Span<const std::uint8_t> linuxBytesOf(const Vector<std::uint8_t>& table)
{
    return {table.data(), table.size()};
}

Canvas::GlyphFit linuxFitOf(FT_Face face)
{
    return canvasFitOf(linuxBytesOf(linuxTableOf(face, canvasFitTable)));
}

double linuxKnotWidthOf(FT_Face face)
{
    const auto* name = FT_Get_Postscript_Name(face);

    return name != nullptr ? canvasKnotWidthOf(name) : Canvas::defaultKnotWidth;
}

std::optional<Canvas::GlyphZones> linuxZonesOf(const LinuxCanvasFace& canvasFace)
{
    auto* face = canvasFace.face;

    if (canvasFace.synthetic.shear != 0.f || face->units_per_EM == 0)
        return std::nullopt;

    const auto xHeightTop = linuxOutlineTopOf(face, "o");
    const auto capTop = linuxOutlineTopOf(face, "X");

    if (!xHeightTop || !capTop)
        return std::nullopt;

    auto zones = Canvas::GlyphZones {};
    zones.xHeightTop = *xHeightTop;
    zones.capTop = *capTop;
    zones.fontTop =
        (double) face->bbox.yMax * canvasOutlineEm / (double) face->units_per_EM;
    zones.fit = linuxFitOf(face);
    zones.knotWidth = linuxKnotWidthOf(face);

    return zones;
}

struct LinuxOutlinePath
{
    static Canvas::Point pointOf(const FT_Vector& point)
    {
        return {(double) point.x / linuxUnitsPerPixel,
                (double) point.y / linuxUnitsPerPixel};
    }

    static LinuxOutlinePath& of(void* user) { return *(LinuxOutlinePath*) user; }

    void finishContour()
    {
        if (!path.isEmpty())
            path.close();
    }

    static int moveTo(const FT_Vector* to, void* user)
    {
        of(user).finishContour();
        of(user).path.moveTo(pointOf(*to));
        return 0;
    }

    static int lineTo(const FT_Vector* to, void* user)
    {
        of(user).path.lineTo(pointOf(*to));
        return 0;
    }

    static int conicTo(const FT_Vector* control, const FT_Vector* to, void* user)
    {
        of(user).path.quadTo(pointOf(*control), pointOf(*to));
        return 0;
    }

    static int cubicTo(const FT_Vector* control1,
                       const FT_Vector* control2,
                       const FT_Vector* to,
                       void* user)
    {
        of(user).path.cubicTo(pointOf(*control1), pointOf(*control2), pointOf(*to));
        return 0;
    }

    Canvas::Path path;
};

Canvas::Path linuxPathOf(FT_Outline& outline)
{
    auto result = LinuxOutlinePath {};
    const auto funcs = FT_Outline_Funcs {LinuxOutlinePath::moveTo,
                                         LinuxOutlinePath::lineTo,
                                         LinuxOutlinePath::conicTo,
                                         LinuxOutlinePath::cubicTo,
                                         0,
                                         0};

    if (FT_Outline_Decompose(&outline, &funcs, &result) != 0)
        return {};

    result.finishContour();

    return result.path;
}
} // namespace

FontMetrics
    linuxCanvasMetricsOf(FT_Face face, float pixelSize, const FontMetrics& platform)
{
    const auto fontHeader = linuxTableOf(face, fontHeaderTable);
    const auto horizontalHeader = linuxTableOf(face, horizontalHeaderTable);
    const auto windowsMetrics = linuxTableOf(face, windowsMetricsTable);
    const auto styleAttributes = linuxTableOf(face, styleAttributesTable);

    return withCanvasLineMetrics(platform,
                                 {linuxBytesOf(fontHeader),
                                  linuxBytesOf(horizontalHeader),
                                  linuxBytesOf(windowsMetrics),
                                  linuxBytesOf(styleAttributes)},
                                 pixelSize);
}

void LinuxSyntheticStyles::applyTo(FT_Outline& outline, float pixelsPerEm) const
{
    if (shear != 0.f)
    {
        auto matrix =
            FT_Matrix {0x10000, (FT_Fixed) std::lround(shear * 65536.0), 0, 0x10000};

        FT_Outline_Transform(&outline, &matrix);
    }

    if (boldRatio != 0.f)
    {
        const auto strength = (FT_Pos) std::lround(boldRatio * pixelsPerEm * 64.0);

        FT_Outline_EmboldenXY(&outline, strength, 0);
    }
}

const LinuxCanvasGlyphs::StyledFace&
    LinuxCanvasGlyphs::styledFaceOf(const LinuxCanvasFace& face)
{
    const auto found = styledFaces.find(face.face);

    if (found != styledFaces.end())
        return found->second;

    auto styled = StyledFace {};
    styled.outlineSize = linuxMakeOutlineSize(face.face);

    if (styled.outlineSize != nullptr)
    {
        const auto active = LinuxActiveSize {face.face, styled.outlineSize};
        styled.style = canvasStyleOf(face.pixelSize, linuxZonesOf(face));
    }

    return styledFaces.emplace(face.face, styled).first->second;
}

bool LinuxCanvasGlyphs::draw(GlyphBitmap& bitmap,
                             const LinuxCanvasFace& face,
                             std::uint32_t glyph,
                             const RasterRequest& request)
{
    const auto& styled = styledFaceOf(face);

    if (styled.outlineSize == nullptr)
        return false;

    const auto active = LinuxActiveSize {face.face, styled.outlineSize};
    auto* outline = linuxLoadOutline(face.face, glyph);

    if (outline == nullptr)
        return false;

    face.synthetic.applyTo(*outline, (float) canvasOutlineEm);

    return drawCanvasMask(bitmap, linuxPathOf(*outline), styled.style, request);
}
} // namespace eacp::Text::LinuxText
