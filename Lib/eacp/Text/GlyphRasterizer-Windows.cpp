#include "GlyphRasterizer.h"
#include "CanvasGlyphs-Windows.h"
#include "Utf8.h"

#include <eacp/Core/Utils/WinInclude.h>
#include <eacp/Graphics/D2D-Windows.h>
#include <eacp/Core/Utils/Strings.h>
#include <eacp/Graphics/Image/ImageOps.h>

#include <d2d1.h>
#include <dwrite_3.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>

namespace eacp::Text
{
namespace
{
using Microsoft::WRL::ComPtr;

constexpr auto antialiasMode = DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE;
constexpr auto textureType = DWRITE_TEXTURE_ALIASED_1x1;

IDWriteFactory2* dwriteFactory()
{
    static auto instance = []
    {
        auto created = ComPtr<IDWriteFactory2>();

        DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,
                            __uuidof(IDWriteFactory2),
                            reinterpret_cast<IUnknown**>(created.GetAddressOf()));

        return created;
    }();

    return instance.Get();
}

DWRITE_FONT_WEIGHT weightFor(const FontVariant& variant)
{
    return static_cast<DWRITE_FONT_WEIGHT>(weightClass(variant.weight));
}

DWRITE_FONT_STYLE slantFor(const FontVariant& variant)
{
    return variant.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL;
}

constexpr float obliqueSlant = -14.f;

struct AxisRequest
{
    Vector<DWRITE_FONT_AXIS_VALUE> values;
    int supplied = DWRITE_FONT_SIMULATIONS_NONE;
};

AxisRequest axisRequestFor(IDWriteFontResource* resource,
                           IDWriteFont* matched,
                           const FontVariant& variant)
{
    auto request = AxisRequest {};

    if (resource == nullptr || matched == nullptr)
        return request;

    const auto count = resource->GetFontAxisCount();

    if (count == 0)
        return request;

    auto defaults = Vector<DWRITE_FONT_AXIS_VALUE>((int) count);
    auto ranges = Vector<DWRITE_FONT_AXIS_RANGE>((int) count);

    if (FAILED(resource->GetDefaultFontAxisValues(defaults.data(), count))
        || FAILED(resource->GetFontAxisRanges(ranges.data(), count)))
        return request;

    const auto wanted = weightClass(variant.weight);
    const auto wantsWeight =
        wanted != weightClass(static_cast<int>(matched->GetWeight()));
    const auto wantsSlant =
        variant.italic && matched->GetStyle() == DWRITE_FONT_STYLE_NORMAL;

    auto hasItalicAxis = false;

    for (auto index = UINT32 {}; index < count; ++index)
        if (defaults[index].axisTag == DWRITE_FONT_AXIS_TAG_ITALIC)
            hasItalicAxis = true;

    for (auto index = UINT32 {}; index < count; ++index)
    {
        const auto tag = defaults[index].axisTag;
        const auto& range = ranges[index];
        const auto clamped = [&range](float value)
        { return std::clamp(value, range.minValue, range.maxValue); };

        if (tag == DWRITE_FONT_AXIS_TAG_WEIGHT && wantsWeight)
        {
            request.values.push_back({tag, clamped(static_cast<float>(wanted))});
            request.supplied |= DWRITE_FONT_SIMULATIONS_BOLD;
        }
        else if (tag == DWRITE_FONT_AXIS_TAG_ITALIC && wantsSlant)
        {
            request.values.push_back({tag, clamped(1.f)});
            request.supplied |= DWRITE_FONT_SIMULATIONS_OBLIQUE;
        }
        else if (tag == DWRITE_FONT_AXIS_TAG_SLANT && wantsSlant && !hasItalicAxis)
        {
            request.values.push_back({tag, clamped(obliqueSlant)});
            request.supplied |= DWRITE_FONT_SIMULATIONS_OBLIQUE;
        }
    }

    return request;
}

Vector<DWRITE_FONT_AXIS_VALUE> axisValuesOf(IDWriteFontFace* face)
{
    auto values = Vector<DWRITE_FONT_AXIS_VALUE> {};
    auto varying = ComPtr<IDWriteFontFace5>();

    if (face == nullptr
        || FAILED(face->QueryInterface(IID_PPV_ARGS(varying.GetAddressOf())))
        || !varying->HasVariations())
        return values;

    values.resize(varying->GetFontAxisValueCount());

    if (FAILED(varying->GetFontAxisValues(values.data(),
                                          static_cast<UINT32>(values.size()))))
        values.clear();

    return values;
}

bool sameAxisValues(IDWriteFontFace* a, IDWriteFontFace* b)
{
    const auto first = axisValuesOf(a);
    const auto second = axisValuesOf(b);
    const auto isSame =
        [](const DWRITE_FONT_AXIS_VALUE& x, const DWRITE_FONT_AXIS_VALUE& y)
    { return x.axisTag == y.axisTag && x.value == y.value; };

    return std::equal(
        first.begin(), first.end(), second.begin(), second.end(), isSame);
}

struct CollectedRun
{
    ComPtr<IDWriteFontFace> face;
    float emSize = 0.f;
    float baselineX = 0.f;
    Vector<UINT16> glyphs;
    Vector<float> advances;
    Vector<DWRITE_GLYPH_OFFSET> offsets;

    // In UTF-16 units of the whole string.
    Vector<UINT32> firstPosition;
};

// Same files, index and simulations, apart from those in `ignored`.
bool sameFontFace(IDWriteFontFace* a,
                  IDWriteFontFace* b,
                  int ignored = DWRITE_FONT_SIMULATIONS_NONE)
{
    if (a == b)
        return true;

    if (a == nullptr || b == nullptr)
        return false;

    if (a->GetIndex() != b->GetIndex()
        || (a->GetSimulations() & ~ignored) != (b->GetSimulations() & ~ignored))
        return false;

    const auto filesOf = [](IDWriteFontFace* face)
    {
        auto keys = Vector<std::string> {};
        auto count = UINT32 {};

        if (FAILED(face->GetFiles(&count, nullptr)) || count == 0)
            return keys;

        auto raw = Vector<IDWriteFontFile*>((int) count);

        if (FAILED(face->GetFiles(&count, raw.data())))
            return keys;

        for (auto index = UINT32 {}; index < count; ++index)
        {
            auto file = ComPtr<IDWriteFontFile> {};
            file.Attach(raw[index]);

            const void* key = nullptr;
            auto size = UINT32 {};

            if (SUCCEEDED(file->GetReferenceKey(&key, &size)) && key != nullptr)
                keys.emplace_back(static_cast<const char*>(key), size);
            else
                keys.emplace_back();
        }

        return keys;
    };

    return filesOf(a) == filesOf(b);
}

// Lives on the stack for one Draw; its reference counting is inert.
class RunCollector final : public IDWriteTextRenderer
{
public:
    Vector<CollectedRun> runs;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,
                                             void** object) noexcept override
    {
        if (id == __uuidof(IUnknown) || id == __uuidof(IDWritePixelSnapping)
            || id == __uuidof(IDWriteTextRenderer))
        {
            *object = this;
            return S_OK;
        }

        *object = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() noexcept override { return 1; }
    ULONG STDMETHODCALLTYPE Release() noexcept override { return 1; }

    HRESULT STDMETHODCALLTYPE
        IsPixelSnappingDisabled(void*, BOOL* isDisabled) noexcept override
    {
        *isDisabled = TRUE;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE
        GetCurrentTransform(void*, DWRITE_MATRIX* transform) noexcept override
    {
        *transform = DWRITE_MATRIX {1.f, 0.f, 0.f, 1.f, 0.f, 0.f};
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void*,
                                              FLOAT* pixelsPerDip) noexcept override
    {
        *pixelsPerDip = 1.f;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE
        DrawGlyphRun(void*,
                     FLOAT baselineOriginX,
                     FLOAT,
                     DWRITE_MEASURING_MODE,
                     const DWRITE_GLYPH_RUN* glyphRun,
                     const DWRITE_GLYPH_RUN_DESCRIPTION* description,
                     IUnknown*) noexcept override
    {
        if (glyphRun == nullptr || glyphRun->glyphCount == 0)
            return S_OK;

        auto run = CollectedRun {};
        run.face = glyphRun->fontFace;
        run.emSize = glyphRun->fontEmSize;
        run.baselineX = baselineOriginX;
        run.glyphs.assign(glyphRun->glyphIndices,
                          glyphRun->glyphIndices + glyphRun->glyphCount);
        run.advances.assign(glyphRun->glyphAdvances,
                            glyphRun->glyphAdvances + glyphRun->glyphCount);

        if (glyphRun->glyphOffsets != nullptr)
            run.offsets.assign(glyphRun->glyphOffsets,
                               glyphRun->glyphOffsets + glyphRun->glyphCount);
        else
            run.offsets.assign((int) glyphRun->glyphCount, DWRITE_GLYPH_OFFSET {});

        run.firstPosition.assign((int) glyphRun->glyphCount, UINT32_MAX);

        if (description != nullptr && description->clusterMap != nullptr)
            for (auto position = UINT32 {}; position < description->stringLength;
                 ++position)
            {
                const auto glyph = description->clusterMap[position];

                if (glyph < glyphRun->glyphCount)
                    run.firstPosition[glyph] =
                        std::min(run.firstPosition[glyph],
                                 description->textPosition + position);
            }

        auto last = description != nullptr ? description->textPosition : UINT32 {};

        for (auto& position: run.firstPosition)
        {
            if (position == UINT32_MAX)
                position = last;

            last = position;
        }

        runs.add(std::move(run));

        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DrawUnderline(
        void*, FLOAT, FLOAT, const DWRITE_UNDERLINE*, IUnknown*) noexcept override
    {
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DrawStrikethrough(void*,
                                                FLOAT,
                                                FLOAT,
                                                const DWRITE_STRIKETHROUGH*,
                                                IUnknown*) noexcept override
    {
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DrawInlineObject(void*,
                                               FLOAT,
                                               FLOAT,
                                               IDWriteInlineObject*,
                                               BOOL,
                                               BOOL,
                                               IUnknown*) noexcept override
    {
        return S_OK;
    }
};

struct ColorLayer
{
    ComPtr<IDWriteGlyphRunAnalysis> analysis;
    RECT bounds {};
    DWRITE_COLOR_F color {};
};
} // namespace

struct GlyphRasterizer::Native
{
    explicit Native(const FontRequest& requestToUse)
        : request(requestToUse)
    {
        auto* factory = dwriteFactory();

        if (factory == nullptr)
            return;

        collection = Graphics::getFontCollection();

        if (!collection)
            return;

        family = resolveFamily();

        if (family.empty())
            return;

        valid = faceFor({}) != nullptr;
    }

    std::wstring resolveFamily() const
    {
        if (auto resolved =
                Graphics::resolveFontFamilyName(Strings::widen(request.family));
            !resolved.empty())
            return resolved;

        for (const auto* candidate: {L"Segoe UI", L"Arial", L"Consolas"})
            if (hasFamily(candidate))
                return candidate;

        return {};
    }

    bool hasFamily(const std::wstring& name) const
    {
        auto index = UINT32 {};
        auto exists = BOOL {};

        return collection
               && SUCCEEDED(
                   collection->FindFamilyName(name.c_str(), &index, &exists))
               && exists;
    }

    ComPtr<IDWriteFontFace> createFace(const FontVariant& variant) const
    {
        auto index = UINT32 {};
        auto exists = BOOL {};

        if (!collection || family.empty())
            return {};

        if (FAILED(collection->FindFamilyName(family.c_str(), &index, &exists))
            || !exists)
            return {};

        auto fontFamily = ComPtr<IDWriteFontFamily>();

        if (FAILED(collection->GetFontFamily(index, fontFamily.GetAddressOf())))
            return {};

        auto font = ComPtr<IDWriteFont>();

        if (FAILED(fontFamily->GetFirstMatchingFont(weightFor(variant),
                                                    DWRITE_FONT_STRETCH_NORMAL,
                                                    slantFor(variant),
                                                    font.GetAddressOf())))
            return {};

        auto face = ComPtr<IDWriteFontFace>();

        if (FAILED(font->CreateFontFace(face.GetAddressOf())))
            return {};

        const auto simulations = missingTraits(font.Get(), variant);

        const auto variedSimulations = static_cast<DWRITE_FONT_SIMULATIONS>(
            simulations | matchedOblique(font.Get(), variant));

        if (auto varied =
                alongItsOwnAxes(face, font.Get(), variant, variedSimulations))
            return varied;

        auto simulated = withSimulations(face.Get(), simulations);

        if (withholdsSyntheticItalic(variant))
            return withoutOblique(simulated);

        return simulated;
    }

    static int matchedOblique(IDWriteFont* matched, const FontVariant& variant)
    {
        if (withholdsSyntheticItalic(variant))
            return DWRITE_FONT_SIMULATIONS_NONE;

        return matched->GetSimulations() & DWRITE_FONT_SIMULATIONS_OBLIQUE;
    }

    static ComPtr<IDWriteFontFace>
        alongItsOwnAxes(const ComPtr<IDWriteFontFace>& face,
                        IDWriteFont* matched,
                        const FontVariant& variant,
                        DWRITE_FONT_SIMULATIONS simulations)
    {
        auto varying = ComPtr<IDWriteFontFace5>();

        if (FAILED(face.As(&varying)) || !varying->HasVariations())
            return {};

        auto resource = ComPtr<IDWriteFontResource>();

        if (FAILED(varying->GetFontResource(resource.GetAddressOf())))
            return {};

        const auto request = axisRequestFor(resource.Get(), matched, variant);

        if (request.values.empty())
            return {};

        const auto rest =
            static_cast<DWRITE_FONT_SIMULATIONS>(simulations & ~request.supplied);
        const auto count = static_cast<UINT32>(request.values.size());
        auto varied = ComPtr<IDWriteFontFace5>();

        if (FAILED(resource->CreateFontFace(
                rest, request.values.data(), count, varied.GetAddressOf())))
            return {};

        return varied;
    }

    static DWRITE_FONT_SIMULATIONS missingTraits(IDWriteFont* font,
                                                 const FontVariant& variant)
    {
        auto simulations = int {DWRITE_FONT_SIMULATIONS_NONE};

        if (variant.weight >= 600
            && font->GetWeight() < DWRITE_FONT_WEIGHT_SEMI_BOLD)
            simulations |= DWRITE_FONT_SIMULATIONS_BOLD;

        if (wantsSyntheticItalic(variant,
                                 font->GetStyle() != DWRITE_FONT_STYLE_NORMAL))
            simulations |= DWRITE_FONT_SIMULATIONS_OBLIQUE;

        return static_cast<DWRITE_FONT_SIMULATIONS>(simulations);
    }

    static ComPtr<IDWriteFontFace>
        withoutOblique(const ComPtr<IDWriteFontFace>& face)
    {
        const auto simulations = face->GetSimulations();

        if ((simulations & DWRITE_FONT_SIMULATIONS_OBLIQUE) == 0)
            return face;

        return rebuiltWith(face.Get(),
                           static_cast<DWRITE_FONT_SIMULATIONS>(
                               simulations & ~DWRITE_FONT_SIMULATIONS_OBLIQUE));
    }

    static ComPtr<IDWriteFontFace>
        withSimulations(IDWriteFontFace* face, DWRITE_FONT_SIMULATIONS simulations)
    {
        if (simulations == DWRITE_FONT_SIMULATIONS_NONE)
            return face;

        return rebuiltWith(face, simulations);
    }

    static ComPtr<IDWriteFontFace> rebuiltWith(IDWriteFontFace* face,
                                               DWRITE_FONT_SIMULATIONS simulations)
    {
        auto fileCount = UINT32 {};

        if (FAILED(face->GetFiles(&fileCount, nullptr)) || fileCount == 0)
            return face;

        auto raw = Vector<IDWriteFontFile*>((int) fileCount);

        if (FAILED(face->GetFiles(&fileCount, raw.data())))
            return face;

        // GetFiles hands back references the caller owns.
        auto owned = Vector<ComPtr<IDWriteFontFile>>((int) fileCount);

        for (auto index = UINT32 {}; index < fileCount; ++index)
            owned[index].Attach(raw[index]);

        auto derived = ComPtr<IDWriteFontFace>();

        dwriteFactory()->CreateFontFace(face->GetType(),
                                        fileCount,
                                        raw.data(),
                                        face->GetIndex(),
                                        simulations,
                                        derived.GetAddressOf());

        return derived ? derived : ComPtr<IDWriteFontFace>(face);
    }

    const WindowsText::WindowsLayoutFace&
        layoutFaceFor(const FontVariant& variant) const
    {
        const auto key = faceKeyOf(variant);
        const auto found = variants.find(key);

        if (found != variants.end())
            return found->second;

        auto created =
            WindowsText::WindowsLayoutFace {createFace(variant), collection, family};

        if (request.engine == GlyphEngine::Canvas)
            created = WindowsText::windowsAtOpticalSize(created, request.pointSize);

        return variants.emplace(key, created).first->second;
    }

    IDWriteFontFace* faceFor(const FontVariant& variant) const
    {
        return layoutFaceFor(variant).face.Get();
    }

    FontMetrics metrics(const FontVariant& variant) const
    {
        auto result = FontMetrics {};
        auto* face = faceFor(variant);

        if (face == nullptr)
            return result;

        auto fontMetrics = DWRITE_FONT_METRICS {};
        face->GetMetrics(&fontMetrics);

        const auto perUnit =
            request.pixelSize() / static_cast<float>(fontMetrics.designUnitsPerEm);

        result.ascent = fontMetrics.ascent * perUnit;
        result.descent = fontMetrics.descent * perUnit;

        result.leading = std::max(0.f, fontMetrics.lineGap * perUnit);

        const auto reference = UINT32 {'M'};
        auto glyph = UINT16 {};

        if (SUCCEEDED(face->GetGlyphIndices(&reference, 1, &glyph)) && glyph != 0)
            result.advance = advanceOf(face, glyph, request.pixelSize());

        if (request.engine == GlyphEngine::Canvas)
            return WindowsText::windowsCanvasMetricsOf({face, request.pixelSize()},
                                                       result);

        return result;
    }

    static float advanceOf(IDWriteFontFace* face, UINT16 glyph, float emSize)
    {
        auto fontMetrics = DWRITE_FONT_METRICS {};
        face->GetMetrics(&fontMetrics);

        auto glyphMetrics = DWRITE_GLYPH_METRICS {};

        if (FAILED(face->GetDesignGlyphMetrics(&glyph, 1, &glyphMetrics, FALSE)))
            return 0.f;

        return glyphMetrics.advanceWidth * emSize
               / static_cast<float>(fontMetrics.designUnitsPerEm);
    }

    struct FallbackFace
    {
        ComPtr<IDWriteFontFace> face;
        float emSize = 0.f;
    };

    static bool isRequestedWithoutItsLean(IDWriteFontFace* face,
                                          IDWriteFontFace* requested)
    {
        const auto leans =
            (requested->GetSimulations() & DWRITE_FONT_SIMULATIONS_OBLIQUE) != 0;

        return leans
               && sameFontFace(face, requested, DWRITE_FONT_SIMULATIONS_OBLIQUE)
               && sameAxisValues(face, requested);
    }

    int fontIndexOf(IDWriteFontFace* face,
                    float emSize,
                    IDWriteFontFace* requested,
                    const FontVariant& variant) const
    {
        const auto ignored = withholdsSyntheticItalic(variant)
                                 ? DWRITE_FONT_SIMULATIONS_OBLIQUE
                                 : DWRITE_FONT_SIMULATIONS_NONE;

        if (face == nullptr || sameFontFace(face, requested, ignored)
            || isRequestedWithoutItsLean(face, requested))
            return 0;

        const auto isFallback = [&](IDWriteFontFace* fallback)
        { return sameFontFace(fallback, face) && sameAxisValues(fallback, face); };

        for (auto index = 0; index < fallbacks.size(); ++index)
            if (isFallback(fallbacks[index].face.Get()))
                return index + 1;

        if (fallbacks.size() >= 255)
            return 0;

        fallbacks.push_back({face, emSize});

        return fallbacks.size();
    }

    struct FaceAt
    {
        IDWriteFontFace* face = nullptr;
        float emSize = 0.f;
    };

    FaceAt faceOf(GlyphKey key, const FontVariant& variant) const
    {
        if (key.font == 0)
            return {faceFor(variant), request.pixelSize()};

        const auto index = key.font - 1;

        if (index < 0 || index >= fallbacks.size())
            return {};

        return {fallbacks[index].face.Get(), fallbacks[index].emSize};
    }

    bool usesCanvas() const { return request.engine == GlyphEngine::Canvas; }

    // DirectWrite lays out no text at a size of 0 or below, or NaN.
    bool hasLayoutSize() const
    {
        return request.pixelSize() > 0.f && std::isfinite(request.pixelSize());
    }

    static void collapse(ShapedRun& run)
    {
        for (auto& glyph: run.glyphs)
        {
            glyph.x = 0.f;
            glyph.y = 0.f;
        }

        run.advance = 0.f;
    }

    ShapedRun shape(std::string_view text, const FontVariant& variant) const
    {
        auto result = ShapedRun {};
        auto* factory = dwriteFactory();
        const auto& layoutFace = layoutFaceFor(variant);
        auto* requested = layoutFace.face.Get();

        if (factory == nullptr || requested == nullptr || text.empty())
            return result;

        const auto collapses = usesCanvas() && !hasLayoutSize();
        auto format = ComPtr<IDWriteTextFormat>();

        if (FAILED(factory->CreateTextFormat(layoutFace.family.c_str(),
                                             layoutFace.collection.Get(),
                                             weightFor(variant),
                                             slantFor(variant),
                                             DWRITE_FONT_STRETCH_NORMAL,
                                             collapses ? 1.f : request.pixelSize(),
                                             L"en-us",
                                             format.GetAddressOf())))
            return result;

        format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);

        const auto utf16 = toUtf16WithByteOffsets(text);
        auto layout = ComPtr<IDWriteTextLayout>();

        if (FAILED(factory->CreateTextLayout(
                reinterpret_cast<const wchar_t*>(utf16.units.c_str()),
                static_cast<UINT32>(utf16.units.size()),
                format.Get(),
                1.0e6f,
                1.0e6f,
                layout.GetAddressOf())))
            return result;

        if (const auto axes = axisValuesOf(requested); !axes.empty())
            if (auto varying = ComPtr<IDWriteTextLayout4>();
                SUCCEEDED(layout.As(&varying)))
                varying->SetFontAxisValues(
                    axes.data(),
                    static_cast<UINT32>(axes.size()),
                    {0, static_cast<UINT32>(utf16.units.size())});

        auto collector = RunCollector {};

        if (FAILED(layout->Draw(nullptr, &collector, 0.f, 0.f)))
            return result;

        for (const auto& run: collector.runs)
        {
            const auto fontIndex =
                fontIndexOf(run.face.Get(), run.emSize, requested, variant);
            auto pen = run.baselineX;

            for (auto index = 0; index < run.glyphs.size(); ++index)
            {
                const auto unit = std::min((int) run.firstPosition[index],
                                           utf16.byteOf.size() - 1);

                result.glyphs.add({{run.glyphs[index], fontIndex},
                                   pen + run.offsets[index].advanceOffset,
                                   run.offsets[index].ascenderOffset,
                                   utf16.byteOf[unit]});

                pen += run.advances[index];
            }
        }

        auto metrics = DWRITE_TEXT_METRICS {};

        if (SUCCEEDED(layout->GetMetrics(&metrics)))
            result.advance = metrics.widthIncludingTrailingWhitespace;

        if (collapses)
            collapse(result);

        return result;
    }

    GlyphBitmap rasterize(GlyphKey key,
                          const FontVariant& variant,
                          const RasterRequest& requestToUse) const
    {
        auto result = GlyphBitmap {};
        const auto at = faceOf(key, variant);

        if (at.face == nullptr)
            return result;

        auto glyph = static_cast<UINT16>(key.glyph);

        result.valid = true;
        result.advance = advanceOf(at.face, glyph, at.emSize);

        if (usesCanvas())
        {
            if (!hasLayoutSize() || !std::isfinite(result.advance))
                result.advance = 0.f;

            if (!isCanvasMaskSide(request.pixelSize()))
                return result;
        }

        auto advance = FLOAT {0.f};
        auto offset = DWRITE_GLYPH_OFFSET {};
        auto run = DWRITE_GLYPH_RUN {};

        run.fontFace = at.face;
        run.fontEmSize = at.emSize;
        run.glyphCount = 1;
        run.glyphIndices = &glyph;
        run.glyphAdvances = &advance;
        run.glyphOffsets = &offset;

        if (!drawColorGlyph(run, result)
            && !drawCanvasGlyph(at, glyph, requestToUse, result))
            drawMask(run, result, requestToUse.subpixelX);

        return result;
    }

    bool drawCanvasGlyph(const FaceAt& at,
                         UINT16 glyph,
                         const RasterRequest& raster,
                         GlyphBitmap& bitmap) const
    {
        return usesCanvas()
               && canvasGlyphs.draw(bitmap, {at.face, at.emSize}, glyph, raster);
    }

    ComPtr<IDWriteGlyphRunAnalysis>
        analyse(const DWRITE_GLYPH_RUN& run, float baselineX, float baselineY) const
    {
        auto analysis = ComPtr<IDWriteGlyphRunAnalysis>();
        auto* factory = dwriteFactory();

        if (factory == nullptr)
            return analysis;

        factory->CreateGlyphRunAnalysis(&run,
                                        nullptr,
                                        DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC,
                                        DWRITE_MEASURING_MODE_NATURAL,
                                        DWRITE_GRID_FIT_MODE_DEFAULT,
                                        antialiasMode,
                                        baselineX,
                                        baselineY,
                                        analysis.GetAddressOf());

        return analysis;
    }

    static bool measure(IDWriteGlyphRunAnalysis* analysis, RECT& bounds)
    {
        if (FAILED(analysis->GetAlphaTextureBounds(textureType, &bounds)))
            return false;

        return bounds.right > bounds.left && bounds.bottom > bounds.top;
    }

    void drawMask(const DWRITE_GLYPH_RUN& run,
                  GlyphBitmap& bitmap,
                  float subpixelX) const
    {
        auto analysis = analyse(run, std::clamp(subpixelX, 0.f, 1.f), 0.f);
        auto bounds = RECT {};

        if (!analysis || !measure(analysis.Get(), bounds))
            return;

        takeBounds(bounds, bitmap);

        bitmap.pixels.resize(bitmap.width * bitmap.height);

        if (FAILED(analysis->CreateAlphaTexture(
                textureType,
                &bounds,
                bitmap.pixels.data(),
                static_cast<UINT32>(bitmap.pixels.size()))))
        {
            bitmap.width = 0;
            bitmap.height = 0;
            bitmap.pixels.clear();
        }
    }

    static void takeBounds(const RECT& bounds, GlyphBitmap& bitmap)
    {
        bitmap.width = bounds.right - bounds.left;
        bitmap.height = bounds.bottom - bounds.top;
        bitmap.bearingX = static_cast<float>(bounds.left);

        bitmap.bearingY = static_cast<float>(-bounds.top);
    }

    // False for a glyph not from a COLR font.
    bool drawColorGlyph(const DWRITE_GLYPH_RUN& run, GlyphBitmap& bitmap) const
    {
        auto* factory = dwriteFactory();
        auto layers = ComPtr<IDWriteColorGlyphRunEnumerator>();

        if (factory == nullptr)
            return false;

        if (FAILED(factory->TranslateColorGlyphRun(0.f,
                                                   0.f,
                                                   &run,
                                                   nullptr,
                                                   DWRITE_MEASURING_MODE_NATURAL,
                                                   nullptr,
                                                   0,
                                                   layers.GetAddressOf()))
            || !layers)
            return false;

        bitmap.format = GlyphFormat::Color;

        const auto collected = collectLayers(layers.Get());

        if (!collected.empty())
            compositeLayers(collected, bitmap);

        return true;
    }

    Vector<ColorLayer> collectLayers(IDWriteColorGlyphRunEnumerator* layers) const
    {
        auto collected = Vector<ColorLayer> {};
        auto hasMore = BOOL {};

        while (SUCCEEDED(layers->MoveNext(&hasMore)) && hasMore)
        {
            const DWRITE_COLOR_GLYPH_RUN* layer = nullptr;

            if (FAILED(layers->GetCurrentRun(&layer)) || layer == nullptr)
                continue;

            auto entry = ColorLayer {};

            entry.analysis = analyse(
                layer->glyphRun, layer->baselineOriginX, layer->baselineOriginY);

            // Palette index 0xffff paints the layer in the text colour.
            entry.color = layer->paletteIndex == 0xffff
                              ? DWRITE_COLOR_F {{1.f}, {1.f}, {1.f}, {1.f}}
                              : layer->runColor;

            if (entry.analysis && measure(entry.analysis.Get(), entry.bounds))
                collected.add(std::move(entry));
        }

        return collected;
    }

    static void compositeLayers(const Vector<ColorLayer>& layers,
                                GlyphBitmap& bitmap)
    {
        auto bounds = layers.front().bounds;

        for (const auto& layer: layers)
        {
            bounds.left = std::min(bounds.left, layer.bounds.left);
            bounds.top = std::min(bounds.top, layer.bounds.top);
            bounds.right = std::max(bounds.right, layer.bounds.right);
            bounds.bottom = std::max(bounds.bottom, layer.bounds.bottom);
        }

        takeBounds(bounds, bitmap);

        const auto pixelCount = bitmap.width * bitmap.height;

        auto accumulated = Vector<float>(pixelCount * 4);

        for (const auto& layer: layers)
            blendLayer(layer, bounds, bitmap.width, accumulated);

        bitmap.pixels.resize(pixelCount * 4);

        for (auto index = 0; index < pixelCount; ++index)
        {
            const auto alpha = accumulated[index * 4 + 3];

            bitmap.pixels[index * 4 + 3] = Graphics::unitToByte(alpha);

            for (auto channel = 0; channel < 3; ++channel)
                bitmap.pixels[index * 4 + channel] =
                    alpha > 0.f ? Graphics::unitToByte(
                                      accumulated[index * 4 + channel] / alpha)
                                : std::uint8_t {};
        }
    }

    static void blendLayer(const ColorLayer& layer,
                           const RECT& bounds,
                           int width,
                           Vector<float>& target)
    {
        const auto layerWidth = layer.bounds.right - layer.bounds.left;
        const auto layerHeight = layer.bounds.bottom - layer.bounds.top;

        auto texture = Vector<std::uint8_t>(layerWidth * layerHeight);

        if (FAILED(layer.analysis->CreateAlphaTexture(
                textureType,
                &layer.bounds,
                texture.data(),
                static_cast<UINT32>(texture.size()))))
            return;

        for (auto y = 0; y < layerHeight; ++y)
        {
            for (auto x = 0; x < layerWidth; ++x)
            {
                const auto source = y * layerWidth + x;
                const auto coverage = texture[source] / 255.f;

                if (coverage <= 0.f)
                    continue;

                const auto alpha = coverage * layer.color.a;
                const auto row = y + layer.bounds.top - bounds.top;
                const auto column = x + layer.bounds.left - bounds.left;
                const auto at = (row * width + column) * 4;

                const float channels[3] = {
                    layer.color.r, layer.color.g, layer.color.b};

                for (auto channel = 0; channel < 3; ++channel)
                    target[at + channel] = channels[channel] * alpha
                                           + target[at + channel] * (1.f - alpha);

                target[at + 3] = alpha + target[at + 3] * (1.f - alpha);
            }
        }
    }

    FontRequest request;
    ComPtr<IDWriteFontCollection> collection;
    std::wstring family;
    mutable std::map<int, WindowsText::WindowsLayoutFace> variants;
    mutable Vector<FallbackFace> fallbacks;
    mutable WindowsText::WindowsCanvasGlyphs canvasGlyphs;
    bool valid = false;
};

GlyphRasterizer::GlyphRasterizer(const FontRequest& request)
    : impl(request)
{
}

GlyphRasterizer::~GlyphRasterizer() = default;

bool GlyphRasterizer::isValid() const
{
    return impl->valid;
}

std::string GlyphRasterizer::resolvedFamily() const
{
    return Strings::narrow(impl->family);
}

FontMetrics GlyphRasterizer::metrics(const FontVariant& variant) const
{
    return impl->metrics(variant);
}

float GlyphRasterizer::scale() const
{
    return impl->request.scale;
}

ShapedRun GlyphRasterizer::shape(std::string_view text,
                                 const FontVariant& variant) const
{
    return impl->shape(text, variant);
}

GlyphBitmap GlyphRasterizer::rasterize(GlyphKey glyph,
                                       const FontVariant& variant,
                                       const RasterRequest& request) const
{
    return impl->rasterize(glyph, variant, request);
}

GlyphBitmap GlyphRasterizer::rasterize(char32_t codepoint, FontStyle style) const
{
    char encoded[4] = {};
    const auto length = encodeUtf8(codepoint, encoded);
    const auto variant = variantOf(style);
    const auto run = impl->shape({encoded, (std::size_t) length}, variant);

    if (run.glyphs.empty())
        return {};

    return impl->rasterize(run.glyphs[0].key, variant, {});
}

const FontRequest& GlyphRasterizer::request() const
{
    return impl->request;
}

std::optional<RegisteredFont> registerMemoryFont(const void* data, int size)
{
    if (data == nullptr || size <= 0)
        return std::nullopt;

    const auto names = Graphics::registerMemoryFontData(data, size);

    if (!names)
        return std::nullopt;

    return RegisteredFont {Strings::narrow(names->family),
                           Strings::narrow(names->postScriptName)};
}
} // namespace eacp::Text
