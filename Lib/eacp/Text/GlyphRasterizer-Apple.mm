#import <CoreGraphics/CoreGraphics.h>
#import <CoreText/CoreText.h>

#include "GlyphRasterizer.h"
#include "Utf8.h"

#include <eacp/Core/ObjC/CFRef.h>
#include <eacp/Core/ObjC/Strings.h>
#include <eacp/Graphics/Image/ImageOps.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <span>

namespace eacp::Text
{
namespace
{
constexpr long variationAxisTag(char a, char b, char c, char d)
{
    return ((long) a << 24) | ((long) b << 16) | ((long) c << 8) | (long) d;
}

constexpr auto weightAxis = variationAxisTag('w', 'g', 'h', 't');
constexpr auto italicAxis = variationAxisTag('i', 't', 'a', 'l');
constexpr auto slantAxis = variationAxisTag('s', 'l', 'n', 't');
constexpr auto opticalSizeAxis = variationAxisTag('o', 'p', 's', 'z');

constexpr float obliqueSlant = -14.f;

// Font smoothing paints up to a pixel outside a glyph's bounding box.
constexpr int smoothingMargin = 1;

constexpr CGFloat inkFor(TextTone tone)
{
    switch (tone)
    {
        case TextTone::Dark:
            return 0.0;
        case TextTone::Middle:
            return 0.5;
        case TextTone::Light:
            return 1.0;
    }

    return 0.0;
}

struct AxisRange
{
    float minimum = 0.f;
    float maximum = 0.f;

    float clamped(float value) const
    {
        return std::clamp(value, minimum, maximum);
    }
};

struct VariationAxes
{
    std::optional<AxisRange> weight;
    std::optional<AxisRange> italic;
    std::optional<AxisRange> slant;
    std::optional<AxisRange> opticalSize;
};

struct AxisTable
{
    bool has(std::size_t offset, std::size_t length) const
    {
        return offset <= bytes.size() && length <= bytes.size() - offset;
    }

    std::uint16_t u16(std::size_t offset) const
    {
        return (std::uint16_t) ((bytes[offset] << 8) | bytes[offset + 1]);
    }

    std::uint32_t u32(std::size_t offset) const
    {
        return ((std::uint32_t) u16(offset) << 16) | u16(offset + 2);
    }

    // To the four decimals CTFontCopyVariationAxes reports.
    float fixed(std::size_t offset) const
    {
        const auto value = (std::int32_t) u32(offset) / 65536.0;

        return (float) (std::trunc(value * 10000.0) / 10000.0);
    }

    std::span<const std::uint8_t> bytes;
};

VariationAxes variationAxesOf(CTFontRef font)
{
    constexpr auto headerLength = std::size_t {16};
    constexpr auto axisLength = std::size_t {20};

    auto result = VariationAxes {};
    CFRef<CFDataRef> data(
        CTFontCopyTable(font, kCTFontTableFvar, kCTFontTableOptionNoOptions));

    if (!data)
        return result;

    const auto table = AxisTable {
        {CFDataGetBytePtr(data.get()), (std::size_t) CFDataGetLength(data.get())}};

    if (!table.has(0, headerLength))
        return result;

    const auto axes = (std::size_t) table.u16(4);
    const auto count = (std::size_t) table.u16(8);
    const auto stride = (std::size_t) table.u16(10);

    if (stride < axisLength || !table.has(axes, count * stride))
        return result;

    for (auto index = std::size_t {0}; index < count; ++index)
    {
        const auto axis = axes + index * stride;
        const auto tag = (long) table.u32(axis);
        const auto range = AxisRange {table.fixed(axis + 4), table.fixed(axis + 12)};

        if (tag == weightAxis)
            result.weight = range;
        else if (tag == italicAxis)
            result.italic = range;
        else if (tag == slantAxis)
            result.slant = range;
        else if (tag == opticalSizeAxis)
            result.opticalSize = range;
    }

    return result;
}

struct AxisSettings
{
    std::optional<float> weight;
    std::optional<float> italic;
    std::optional<float> slant;

    bool any() const { return weight || italic || slant; }
};

AxisSettings axisSettingsFor(const VariationAxes& axes,
                             const FontVariant& wanted,
                             const FontVariant& face)
{
    auto settings = AxisSettings {};
    const auto weight = weightClass(wanted.weight);

    if (axes.weight && weight != weightClass(face.weight))
        settings.weight = axes.weight->clamped((float) weight);

    if (wanted.italic && !face.italic)
    {
        if (axes.italic)
            settings.italic = axes.italic->clamped(1.f);
        else if (axes.slant)
            settings.slant = axes.slant->clamped(obliqueSlant);
    }

    return settings;
}

void setAxis(CFMutableDictionaryRef variation, long tag, std::optional<float> value)
{
    if (!value)
        return;

    const auto amount = *value;

    CFRef<CFNumberRef> key(CFNumberCreate(nullptr, kCFNumberLongType, &tag));
    CFRef<CFNumberRef> number(CFNumberCreate(nullptr, kCFNumberFloatType, &amount));

    CFDictionarySetValue(variation, key.get(), number.get());
}

// Pins an optical-size axis to the point size, not the pixel size; a face
// without one keeps its own tracking. Returns a +1 retained font; callers
// adopt it into a CFRef.
CTFontRef withPinnedAxes(CTFontRef font, float pointSize, const AxisSettings& settings)
{
    if (font == nullptr)
        return nullptr;

    CFRef<CFMutableDictionaryRef> attributes(
        CFDictionaryCreateMutable(nullptr,
                                  2,
                                  &kCFTypeDictionaryKeyCallBacks,
                                  &kCFTypeDictionaryValueCallBacks));

    if (variationAxesOf(font).opticalSize)
    {
        CFRef<CFNumberRef> size(
            CFNumberCreate(nullptr, kCFNumberFloatType, &pointSize));

        CFDictionarySetValue(
            attributes.get(), kCTFontOpticalSizeAttribute, size.get());
    }

    if (settings.any())
    {
        CFRef<CFMutableDictionaryRef> variation(
            CFDictionaryCreateMutable(nullptr,
                                      3,
                                      &kCFTypeDictionaryKeyCallBacks,
                                      &kCFTypeDictionaryValueCallBacks));

        setAxis(variation.get(), weightAxis, settings.weight);
        setAxis(variation.get(), italicAxis, settings.italic);
        setAxis(variation.get(), slantAxis, settings.slant);

        CFDictionarySetValue(attributes.get(), kCTFontVariationAttribute, variation.get());
    }

    CFRef<CTFontDescriptorRef> descriptor(
        CTFontDescriptorCreateWithAttributes(attributes.get()));

    if (auto* pinned = CTFontCreateCopyWithAttributes(font,
                                                      CTFontGetSize(font),
                                                      nullptr,
                                                      descriptor.get()))
        return pinned;

    return (CTFontRef) CFRetain(font);
}

bool isItalicFont(CTFontRef font)
{
    return (CTFontGetSymbolicTraits(font) & kCTFontTraitItalic) != 0;
}

CFRef<CTFontRef> retained(CTFontRef font)
{
    return {(CTFontRef) CFRetain(font)};
}

CFRef<CTFontRef> sheared(CTFontRef font)
{
    constexpr auto degreesToRadians = 3.14159265358979323846 / 180.0;
    const auto shear = (CGFloat) std::tan(syntheticItalicAngle * degreesToRadians);
    const auto matrix = CGAffineTransformMake(1, 0, shear, 1, 0, 0);

    if (auto* leaning =
            CTFontCreateCopyWithAttributes(font, CTFontGetSize(font), &matrix, nullptr))
        return {leaning};

    return retained(font);
}

CFRef<CTFontRef> italicSiblingOf(CTFontRef font)
{
    auto derived = CFRef<CTFontRef> {CTFontCreateCopyWithSymbolicTraits(
        font, 0, nullptr, kCTFontTraitItalic, kCTFontTraitItalic)};

    if (derived && isItalicFont(derived))
        return derived;

    return retained(font);
}

struct VariantFont
{
    CFRef<CTFontRef> shaping;
    CFRef<CTFontRef> drawing;
};

VariantFont variantFontOf(CTFontRef font, bool lacksItalic, const FontVariant& variant)
{
    auto result = VariantFont {};
    result.shaping = lacksItalic ? italicSiblingOf(font) : retained(font);

    const auto leans =
        lacksItalic && wantsSyntheticItalic(variant, isItalicFont(result.shaping.get()));

    result.drawing =
        leans ? sheared(result.shaping.get()) : retained(result.shaping.get());

    return result;
}

VariantFont makeVariant(CTFontRef base, const FontVariant& variant)
{
    auto font = retained(base);

    if (variant.weight >= 600)
        if (auto* derived = CTFontCreateCopyWithSymbolicTraits(
                base, 0, nullptr, kCTFontTraitBold, kCTFontTraitBold))
            font.reset(derived);

    return variantFontOf(
        font.get(), variant.italic && !isItalicFont(font.get()), variant);
}

struct WeightAnchor
{
    float trait;
    int css;
};

constexpr WeightAnchor weightAnchors[] = {{-0.8f, 100},
                                          {-0.6f, 200},
                                          {-0.4f, 300},
                                          {0.0f, 400},
                                          {0.23f, 500},
                                          {0.3f, 600},
                                          {0.4f, 700},
                                          {0.56f, 800},
                                          {0.62f, 900}};

int cssWeightOf(float trait)
{
    auto best = weightAnchors[0];

    for (const auto& anchor: weightAnchors)
        if (std::abs(anchor.trait - trait) < std::abs(best.trait - trait))
            best = anchor;

    return best.css;
}

// By CSS Fonts' matching; smaller is nearer.
int weightDistance(int wanted, int have)
{
    if (have == wanted)
        return 0;

    const auto above = have > wanted;

    if (wanted == 400 && have == 500)
        return 1;

    if (wanted == 500 && have == 400)
        return 1;

    if (wanted <= 500)
        return above ? 1000 + (have - wanted) : 2 + (wanted - have);

    return above ? 2 + (have - wanted) : 1000 + (wanted - have);
}

} // namespace

struct GlyphRasterizer::Native
{
    explicit Native(const FontRequest& requestToUse)
        : request(requestToUse)
    {
        auto name = Strings::toCFString(request.family);

        CFRef<CTFontRef> named(
            CTFontCreateWithName(name, request.pixelSize(), nullptr));

        base.reset(withPinnedAxes(named.get(), request.pointSize, {}));

        if (!base)
            return;

        valid = true;
        resolved = familyNameOf(base.get());
        collectFamilyFaces();
    }

    bool namesAFace() const
    {
        CFRef<CFStringRef> postScriptName(CTFontCopyPostScriptName(base.get()));

        return request.family != resolved
               && Strings::toStdString(postScriptName.get()) == request.family;
    }

    static std::string familyNameOf(CTFontRef font)
    {
        CFRef<CFStringRef> name(CTFontCopyFamilyName(font));

        return Strings::toStdString(name.get());
    }

    struct FamilyFace
    {
        CFRef<CTFontDescriptorRef> descriptor;
        int weight = 400;
        float width = 0.f;
        bool italic = false;
    };

    void collectFamilyFaces()
    {
        const auto named = namesAFace();
        auto family = Strings::toCFString(named ? request.family : resolved);

        const void* keys[] = {named ? kCTFontNameAttribute : kCTFontFamilyNameAttribute};
        const void* values[] = {family.get()};

        CFRef<CFDictionaryRef> attributes(
            CFDictionaryCreate(nullptr,
                               keys,
                               values,
                               1,
                               &kCFTypeDictionaryKeyCallBacks,
                               &kCFTypeDictionaryValueCallBacks));

        CFRef<CTFontDescriptorRef> wanted(
            CTFontDescriptorCreateWithAttributes(attributes));
        CFRef<CFArrayRef> matches(
            CTFontDescriptorCreateMatchingFontDescriptors(wanted, nullptr));

        if (!matches)
            return;

        for (auto index = CFIndex {0}; index < CFArrayGetCount(matches); ++index)
        {
            auto descriptor = (CTFontDescriptorRef) CFArrayGetValueAtIndex(matches, index);
            CFRef<CFDictionaryRef> traits(
                (CFDictionaryRef) CTFontDescriptorCopyAttribute(descriptor,
                                                                kCTFontTraitsAttribute));

            auto face = FamilyFace {};
            face.descriptor.reset((CTFontDescriptorRef) CFRetain(descriptor));

            if (traits)
            {
                if (auto weight = (CFNumberRef) CFDictionaryGetValue(traits,
                                                                     kCTFontWeightTrait))
                {
                    auto value = 0.f;
                    CFNumberGetValue(weight, kCFNumberFloatType, &value);
                    face.weight = cssWeightOf(value);
                }

                if (auto width = (CFNumberRef) CFDictionaryGetValue(traits,
                                                                    kCTFontWidthTrait))
                    CFNumberGetValue(width, kCFNumberFloatType, &face.width);

                if (auto symbolic = (CFNumberRef) CFDictionaryGetValue(
                        traits, kCTFontSymbolicTrait))
                {
                    auto value = std::uint32_t {0};
                    CFNumberGetValue(symbolic, kCFNumberSInt32Type, &value);
                    face.italic = (value & kCTFontTraitItalic) != 0;
                }
            }

            familyFaces.add(std::move(face));
        }
    }

    // Null when the family reported no faces.
    const FamilyFace* nearestFace(const FontVariant& variant) const
    {
        const FamilyFace* best = nullptr;
        auto bestDistance = 0.f;

        for (const auto& face: familyFaces)
        {
            const auto distance = std::abs(face.width) * 1000000.f
                                  + (face.italic != variant.italic ? 10000.f : 0.f)
                                  + (float) weightDistance(variant.weight, face.weight);

            if (best == nullptr || distance < bestDistance)
            {
                best = &face;
                bestDistance = distance;
            }
        }

        return best;
    }

    const VariantFont* variantFor(const FontVariant& variant) const
    {
        if (!base)
            return nullptr;

        const auto key = faceKeyOf(variant);
        auto found = variants.find(key);

        if (found == variants.end())
            found = variants.emplace(key, makeFont(variant)).first;

        return &found->second;
    }

    CTFontRef fontFor(const FontVariant& variant) const
    {
        const auto* font = variantFor(variant);

        return font != nullptr ? font->shaping.get() : nullptr;
    }

    CTFontRef drawingFontFor(const FontVariant& variant) const
    {
        const auto* font = variantFor(variant);

        return font != nullptr ? font->drawing.get() : nullptr;
    }

    bool leansSynthetically(const FontVariant& variant) const
    {
        const auto* font = variantFor(variant);

        return font != nullptr && font->drawing.get() != font->shaping.get();
    }

    VariantFont makeFont(const FontVariant& variant) const
    {
        const auto* face = nearestFace(variant);

        if (face == nullptr)
            return makeVariant(base.get(), variant);

        auto matched = CFRef<CTFontRef> {CTFontCreateWithFontDescriptor(
            face->descriptor.get(), request.pixelSize(), nullptr)};
        const auto settings = axisSettingsFor(variationAxesOf(matched.get()),
                                              variant,
                                              FontVariant {face->weight, face->italic});
        auto font = CFRef<CTFontRef> {
            withPinnedAxes(matched.get(), request.pointSize, settings)};

        if (!font)
            return makeVariant(base.get(), variant);

        const auto missingBold =
            variant.weight >= 600 && face->weight < 600 && !settings.weight;
        const auto missingItalic = variant.italic && !face->italic
                                   && !settings.italic && !settings.slant;

        if (missingBold)
            if (auto* derived = CTFontCreateCopyWithSymbolicTraits(
                    font.get(), 0, nullptr, kCTFontTraitBold, kCTFontTraitBold))
                font.reset(derived);

        return variantFontOf(font.get(), missingItalic, variant);
    }

    FontMetrics metrics(const FontVariant& variant) const
    {
        return metricsOf(fontFor(variant));
    }

    FaceMetrics faceMetrics(int fontIndex, const FontVariant& variant) const
    {
        auto font = fontOf({0, fontIndex}, variant);

        if (font == nullptr)
            font = fontFor(variant);

        if (font == nullptr)
            return {};

        return {familyNameOf(font), metricsOf(font)};
    }

    static FontMetrics metricsOf(CTFontRef font)
    {
        auto result = FontMetrics {};

        if (font == nullptr)
            return result;

        result.ascent = (float) CTFontGetAscent(font);
        result.descent = (float) CTFontGetDescent(font);
        result.leading = (float) CTFontGetLeading(font);

        const UniChar reference = 'M';
        auto glyph = CGGlyph {};

        if (CTFontGetGlyphsForCharacters(font, &reference, &glyph, 1))
            result.advance = (float) CTFontGetAdvancesForGlyphs(
                font, kCTFontOrientationHorizontal, &glyph, nullptr, 1);

        return result;
    }

    int fontIndexOf(CTFontRef runFont, CTFontRef requested) const
    {
        if (runFont == nullptr || CFEqual(runFont, requested))
            return 0;

        for (auto index = 0; index < fallbacks.size(); ++index)
            if (CFEqual(fallbacks[index].get(), runFont))
                return index + 1;

        if (fallbacks.size() >= 255)
            return 0;

        fallbacks.create((CTFontRef) CFRetain(runFont));

        return fallbacks.size();
    }

    CTFontRef drawingFontOf(GlyphKey key, const FontVariant& variant) const
    {
        if (key.font == 0)
            return drawingFontFor(variant);

        auto* fallback = fontOf(key, variant);

        if (fallback == nullptr || isItalicFont(fallback)
            || !leansSynthetically(variant))
            return fallback;

        return shearedFallback(key.font - 1);
    }

    CTFontRef shearedFallback(int index) const
    {
        auto found = shearedFallbacks.find(index);

        if (found == shearedFallbacks.end())
            found = shearedFallbacks
                        .emplace(index, sheared(fallbacks[index].get()))
                        .first;

        return found->second.get();
    }

    CTFontRef fontOf(GlyphKey key, const FontVariant& variant) const
    {
        if (key.font == 0)
            return fontFor(variant);

        const auto index = key.font - 1;

        if (index < 0 || index >= fallbacks.size())
            return nullptr;

        return fallbacks[index].get();
    }

    ShapedRun shape(std::string_view text, const FontVariant& variant) const
    {
        auto result = ShapedRun {};
        auto font = fontFor(variant);

        if (font == nullptr || text.empty())
            return result;

        const auto utf16 = toUtf16WithByteOffsets(text);

        CFRef<CFStringRef> string(CFStringCreateWithCharacters(
            nullptr,
            reinterpret_cast<const UniChar*>(utf16.units.data()),
            (CFIndex) utf16.units.size()));

        const void* keys[] = {kCTFontAttributeName};
        const void* values[] = {font};

        CFRef<CFDictionaryRef> attributes(
            CFDictionaryCreate(nullptr,
                               keys,
                               values,
                               1,
                               &kCFTypeDictionaryKeyCallBacks,
                               &kCFTypeDictionaryValueCallBacks));

        CFRef<CFAttributedStringRef> attributed(
            CFAttributedStringCreate(nullptr, string, attributes));
        CFRef<CTLineRef> line(CTLineCreateWithAttributedString(attributed));

        if (!line)
            return result;

        auto runs = CTLineGetGlyphRuns(line);

        for (auto runIndex = CFIndex {0}; runIndex < CFArrayGetCount(runs); ++runIndex)
        {
            auto run = (CTRunRef) CFArrayGetValueAtIndex(runs, runIndex);
            const auto count = CTRunGetGlyphCount(run);

            if (count <= 0)
                continue;

            auto glyphs = Vector<CGGlyph>((int) count);
            auto positions = Vector<CGPoint>((int) count);
            auto indices = Vector<CFIndex>((int) count);

            CTRunGetGlyphs(run, CFRangeMake(0, 0), glyphs.data());
            CTRunGetPositions(run, CFRangeMake(0, 0), positions.data());
            CTRunGetStringIndices(run, CFRangeMake(0, 0), indices.data());

            auto runFont = (CTFontRef) CFDictionaryGetValue(CTRunGetAttributes(run),
                                                            kCTFontAttributeName);
            const auto fontIndex = fontIndexOf(runFont, font);

            for (auto i = 0; i < glyphs.size(); ++i)
            {
                const auto unit =
                    std::clamp((int) indices[i], 0, utf16.byteOf.size() - 1);

                result.glyphs.add({{glyphs[i], fontIndex},
                                   (float) positions[i].x,
                                   (float) positions[i].y,
                                   utf16.byteOf[unit]});
            }
        }

        result.advance = (float) CTLineGetTypographicBounds(line, nullptr, nullptr, nullptr);

        return result;
    }

    GlyphBitmap rasterize(GlyphKey key,
                          const FontVariant& variant,
                          const RasterRequest& request) const
    {
        auto result = GlyphBitmap {};
        auto shaping = fontOf(key, variant);
        auto font = drawingFontOf(key, variant);

        if (shaping == nullptr || font == nullptr)
            return result;

        auto glyph = (CGGlyph) key.glyph;

        result.valid = true;
        result.advance = (float) CTFontGetAdvancesForGlyphs(
            shaping, kCTFontOrientationHorizontal, &glyph, nullptr, 1);

        const auto colored =
            (CTFontGetSymbolicTraits(font) & kCTFontTraitColorGlyphs) != 0;

        result.format = colored ? GlyphFormat::Color : GlyphFormat::Mask;

        auto bounds = CTFontGetBoundingRectsForGlyphs(
            font, kCTFontOrientationHorizontal, &glyph, nullptr, 1);

        if (CGRectIsNull(bounds) || CGRectIsEmpty(bounds))
            return result; // valid but nothing to draw — a space

        const auto shift = (CGFloat) std::clamp(request.subpixelX, 0.f, 1.f);
        const auto left =
            (int) std::floor(bounds.origin.x + shift) - smoothingMargin;
        const auto bottom = (int) std::floor(bounds.origin.y) - smoothingMargin;
        const auto right =
            (int) std::ceil(bounds.origin.x + shift + bounds.size.width)
            + smoothingMargin;
        const auto top = (int) std::ceil(bounds.origin.y + bounds.size.height)
                         + smoothingMargin;

        result.width = std::max(right - left, 1);
        result.height = std::max(top - bottom, 1);
        result.bearingX = (float) left;
        result.bearingY = (float) top;

        const auto stride = result.width * bytesPerPixel(result.format);
        result.pixels.assign(stride * result.height, std::uint8_t {0});

        CFRef<CGColorSpaceRef> space(colored ? CGColorSpaceCreateDeviceRGB() : nullptr);

        CFRef<CGContextRef> context(CGBitmapContextCreate(
            result.pixels.data(),
            (std::size_t) result.width,
            (std::size_t) result.height,
            8,
            (std::size_t) stride,
            colored ? space.get() : nullptr,
            colored ? kCGImageAlphaPremultipliedLast : kCGImageAlphaOnly));

        if (!context)
            return {};

        CGContextSetShouldAntialias(context, true);

        CGContextSetAllowsFontSmoothing(context, true);
        CGContextSetShouldSmoothFonts(context, true);

        CGContextSetAllowsFontSubpixelPositioning(context, true);
        CGContextSetShouldSubpixelPositionFonts(context, true);
        CGContextSetAllowsFontSubpixelQuantization(context, true);
        CGContextSetShouldSubpixelQuantizeFonts(context, true);

        const auto ink = inkFor(request.tone);
        CGContextSetRGBFillColor(context, ink, ink, ink, 1);

        auto position = CGPointMake((CGFloat) -left + shift, (CGFloat) -bottom);
        CTFontDrawGlyphs(font, &glyph, &position, 1, context);

        if (colored)
            Graphics::unpremultiplyRgba8(result.pixels.data(),
                                         (std::size_t) result.pixels.size() / 4);

        return result;
    }

    FontRequest request;
    CFRef<CTFontRef> base;
    Vector<FamilyFace> familyFaces;
    mutable std::map<int, VariantFont> variants;
    mutable Vector<CFRef<CTFontRef>> fallbacks;
    mutable std::map<int, CFRef<CTFontRef>> shearedFallbacks;
    bool valid = false;
    std::string resolved;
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
    return impl->resolved;
}

FontMetrics GlyphRasterizer::metrics(const FontVariant& variant) const
{
    return impl->metrics(variant);
}

FaceMetrics GlyphRasterizer::faceMetrics(int font, const FontVariant& variant) const
{
    return impl->faceMetrics(font, variant);
}

float GlyphRasterizer::scale() const
{
    return impl->request.scale;
}

ShapedRun GlyphRasterizer::shape(std::string_view text, const FontVariant& variant) const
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

namespace
{
bool faceResolves(const std::string& postScriptName)
{
    auto name = Strings::toCFString(postScriptName);
    CFRef<CTFontRef> font(CTFontCreateWithName(name, 12.f, nullptr));

    if (!font)
        return false;

    CFRef<CFStringRef> resolved(CTFontCopyPostScriptName(font));

    return Strings::toStdString(resolved.get()) == postScriptName;
}
} // namespace

std::optional<RegisteredFont> registerMemoryFont(const void* data, int size)
{
    if (data == nullptr || size <= 0)
        return std::nullopt;

    CFRef<CFDataRef> copied(CFDataCreate(nullptr, (const UInt8*) data, (CFIndex) size));

    if (!copied)
        return std::nullopt;

    CFRef<CGDataProviderRef> provider(CGDataProviderCreateWithCFData(copied));
    CFRef<CGFontRef> font(CGFontCreateWithDataProvider(provider));

    if (!font)
        return std::nullopt;

    auto names = RegisteredFont {};
    CFRef<CFStringRef> postScriptName(CGFontCopyPostScriptName(font));
    names.postScriptName = Strings::toStdString(postScriptName.get());

    CFRef<CTFontRef> face(CTFontCreateWithGraphicsFont(font, 12.f, nullptr, nullptr));

    if (face)
    {
        CFRef<CFStringRef> family(CTFontCopyFamilyName(face));
        names.family = Strings::toStdString(family.get());
    }

    if (names.family.empty() || names.postScriptName.empty())
        return std::nullopt;

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    const auto registered = CTFontManagerRegisterGraphicsFont(font, nullptr);
#pragma clang diagnostic pop

    if (!registered && !faceResolves(names.postScriptName))
        return std::nullopt;

    return names;
}
} // namespace eacp::Text
