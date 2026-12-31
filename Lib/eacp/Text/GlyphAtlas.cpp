#include "GlyphAtlas.h"
#include "Utf8.h"

#include <eacp/GPU/Device/Device.h>

#include <algorithm>
#include <cstring>

namespace eacp::Text
{
namespace
{
constexpr int glyphPadding = 1;
constexpr int minPageSize = 64;
constexpr int maxShapedStrings = 16384;
constexpr int maxPhasesPerPixel = 16;

FontMetrics inPoints(const FontMetrics& pixels, float sourceScale)
{
    const auto scale = sourceScale > 0.f ? sourceScale : 1.f;

    return {pixels.ascent / scale,
            pixels.descent / scale,
            pixels.leading / scale,
            pixels.advance / scale};
}

GPU::TextureFormat textureFormatOf(GlyphFormat format)
{
    return format == GlyphFormat::Color ? GPU::TextureFormat::RGBA8Unorm
                                        : GPU::TextureFormat::R8Unorm;
}
} // namespace

GlyphAtlas::Page::Page(GlyphFormat formatToUse, int size)
    : format(formatToUse)
    , packer(size, size, glyphPadding)
{
}

void GlyphAtlas::Page::allocate()
{
    if (pixels.empty())
        pixels.resize(size() * bytesPerRow());
}

void GlyphAtlas::Page::grow(int newSize)
{
    const auto oldSize = size();
    const auto oldRow = bytesPerRow();

    packer.grow(newSize, newSize);

    if (pixels.empty())
        return;

    const auto newRow = bytesPerRow();
    auto resized = Vector<std::uint8_t>(newSize * newRow);

    for (auto y = 0; y < oldSize; ++y)
        std::memcpy(
            &resized[y * newRow], &pixels[y * oldRow], (std::size_t) oldRow);

    pixels = std::move(resized);

    texture.reset();
    needsFullUpload = true;
    clearDirty();
}

void GlyphAtlas::Page::clear()
{
    packer.clear();
    pixels.fill(std::uint8_t {0});
    needsFullUpload = true;
    clearDirty();
}

void GlyphAtlas::Page::blit(const GlyphBitmap& bitmap, const PackedRect& at)
{
    allocate();

    const auto sourceRow = bitmap.bytesPerRow();

    for (auto y = 0; y < bitmap.height; ++y)
    {
        const auto destOffset =
            (at.y + y) * bytesPerRow() + at.x * bytesPerPixel(format);

        std::memcpy(&pixels[destOffset],
                    &bitmap.pixels[y * sourceRow],
                    (std::size_t) sourceRow);
    }

    markDirty(at.x, at.y, bitmap.width, bitmap.height);
}

void GlyphAtlas::Page::upload()
{
    if (pixels.empty())
        return;

    if (!texture)
    {
        auto descriptor = GPU::TextureDescriptor {};
        descriptor.width = size();
        descriptor.height = size();
        descriptor.format = textureFormatOf(format);

        texture.emplace(
            GPU::Device::shared().makeTexture(descriptor, pixels.data()));

        needsFullUpload = false;
        clearDirty();
        return;
    }

    if (needsFullUpload)
    {
        texture->update(pixels.data());
        needsFullUpload = false;
        clearDirty();
        return;
    }

    if (!dirty)
        return;

    const auto rowBytes = bytesPerRow();
    const auto* start =
        &pixels[dirtyTop * rowBytes + dirtyLeft * bytesPerPixel(format)];

    texture->update({static_cast<float>(dirtyLeft),
                     static_cast<float>(dirtyTop),
                     static_cast<float>(dirtyRight - dirtyLeft),
                     static_cast<float>(dirtyBottom - dirtyTop)},
                    start,
                    rowBytes);

    clearDirty();
}

GPU::Texture& GlyphAtlas::Page::uploadedTexture()
{
    if (!texture)
    {
        allocate();
        upload();
    }

    return *texture;
}

void GlyphAtlas::Page::markDirty(int x, int y, int width, int height)
{
    if (!dirty)
    {
        dirtyLeft = x;
        dirtyTop = y;
        dirtyRight = x + width;
        dirtyBottom = y + height;
        dirty = true;
        return;
    }

    dirtyLeft = std::min(dirtyLeft, x);
    dirtyTop = std::min(dirtyTop, y);
    dirtyRight = std::max(dirtyRight, x + width);
    dirtyBottom = std::max(dirtyBottom, y + height);
}

void GlyphAtlas::Page::clearDirty()
{
    dirty = false;
    dirtyLeft = 0;
    dirtyTop = 0;
    dirtyRight = 0;
    dirtyBottom = 0;
}

GlyphAtlas::GlyphAtlas(FaceFactory factoryToUse,
                       const FontRequest& defaultFace,
                       int initialSize,
                       int maxSize)
    : factory(std::move(factoryToUse))
    , deviceScale(defaultFace.scale > 0.f ? defaultFace.scale : 1.f)
    , maxPageSize(std::max({initialSize, maxSize, minPageSize}))
    , maskPage(GlyphFormat::Mask, std::max(initialSize, minPageSize))
    , colorPage(GlyphFormat::Color, std::max(initialSize, minPageSize))
{
    findOrAddFace(defaultFace.family, defaultFace.pointSize);
}

GlyphAtlas::~GlyphAtlas() = default;

OwningPointer<GlyphSource> GlyphAtlas::makeSource(const std::string& family,
                                                  float pointSize) const
{
    auto request = FontRequest {};
    request.family = family;
    request.pointSize = pointSize;
    request.scale = deviceScale;

    return factory(request);
}

int GlyphAtlas::findOrAddFace(const std::string& family, float pointSize)
{
    for (auto index = 0; index < faces.size(); ++index)
        if (sameFace({faces[index].family, faces[index].pointSize},
                     {family, pointSize}))
            return index;

    auto source = makeSource(family, pointSize);

    if (source == nullptr)
        return 0;

    faces.emplace_back(Face {family, pointSize, std::move(source)});

    return faces.size() - 1;
}

int GlyphAtlas::findOrAddFace(const Font& font)
{
    return findOrAddFace(font.family, font.pointSize);
}

int GlyphAtlas::faceCount() const
{
    return faces.size();
}

float GlyphAtlas::occupancy() const
{
    return maskPage.packer.occupancy();
}

int GlyphAtlas::size(GlyphFormat format) const
{
    const auto& page = format == GlyphFormat::Color ? colorPage : maskPage;

    return page.pixels.empty() ? 0 : page.size();
}

GlyphAtlas::Page& GlyphAtlas::pageFor(GlyphFormat format)
{
    return format == GlyphFormat::Color ? colorPage : maskPage;
}

void GlyphAtlas::setScale(float newScale)
{
    const auto scale = newScale > 0.f ? newScale : 1.f;

    if (scale == deviceScale)
        return;

    deviceScale = scale;

    for (auto& face: faces)
        face.source = makeSource(face.family, face.pointSize);

    dropEverything();
}

std::uint64_t GlyphAtlas::keyFor(
    GlyphKey key, const FontVariant& variant, int face, int phase, TextTone tone)
{
    const auto weight =
        static_cast<std::uint64_t>(weightClass(variant.weight) / 100);
    const auto font = static_cast<std::uint64_t>(std::clamp(key.font, 0, 255));
    const auto faceBits = static_cast<std::uint64_t>(face) & 0x0FFFFFFFu;

    return static_cast<std::uint64_t>(key.glyph & 0xFFFF) | (font << 16)
           | (weight << 24) | (static_cast<std::uint64_t>(variant.italic) << 28)
           | (static_cast<std::uint64_t>(phase & (maxPhasesPerPixel - 1)) << 29)
           | (static_cast<std::uint64_t>(tone) << 33) | (faceBits << 35)
           | (static_cast<std::uint64_t>(withholdsSyntheticItalic(variant)) << 63);
}

std::string GlyphAtlas::shapeKeyFor(std::string_view text,
                                    const FontVariant& variant,
                                    int face)
{
    auto key = std::string {};
    key.reserve(text.size() + 4);
    key += static_cast<char>(face);
    key += static_cast<char>(face >> 8);
    key += static_cast<char>(weightClass(variant.weight) / 100
                             + (variant.italic ? 16 : 0)
                             + (withholdsSyntheticItalic(variant) ? 32 : 0));
    key += text;

    return key;
}

FontMetrics GlyphAtlas::metrics(const FontVariant& variant, int face) const
{
    if (face < 0 || face >= faces.size())
        return {};

    const auto& source = faces[face].source;

    return inPoints(source->metrics(variant), source->scale());
}

FaceMetrics
    GlyphAtlas::faceMetrics(int font, const FontVariant& variant, int face) const
{
    if (face < 0 || face >= faces.size())
        return {};

    const auto& source = faces[face].source;

    auto result = source->faceMetrics(font, variant);
    result.metrics = inPoints(result.metrics, source->scale());

    return result;
}

FontMetrics GlyphAtlas::metrics(FontStyle style, int face) const
{
    return metrics(variantOf(style), face);
}

SubpixelGrid GlyphAtlas::subpixelGrid(int face) const
{
    if (face < 0 || face >= faces.size())
        return {};

    auto grid = faces[face].source->subpixelGrid();
    grid.phases = std::clamp(grid.phases, 1, maxPhasesPerPixel);

    return grid;
}

GlyphSlot GlyphAtlas::glyph(GlyphKey glyphKey,
                            const FontVariant& variant,
                            int face,
                            int phase,
                            TextTone tone)
{
    if (face < 0 || face >= faces.size())
        return {};

    const auto clampedPhase = std::clamp(phase, 0, subpixelGrid(face).phases - 1);
    const auto key = keyFor(glyphKey, variant, face, clampedPhase, tone);
    const auto found = slots.find(key);

    if (found != slots.end())
        return found->second;

    const auto slot = insert(glyphKey, variant, face, clampedPhase, tone);
    slots.emplace(key, slot);

    return slot;
}

GlyphSlot GlyphAtlas::glyph(char32_t codepoint, FontStyle style, int face)
{
    char encoded[4] = {};
    const auto length = encodeUtf8(codepoint, encoded);
    const auto run = shape({encoded, (std::size_t) length}, variantOf(style), face);

    if (run.glyphs.empty())
        return {};

    return run.glyphs[0].slot;
}

ShapedText
    GlyphAtlas::shape(std::string_view text, const FontVariant& variant, int face)
{
    if (face < 0 || face >= faces.size() || text.empty())
        return {};

    const auto key = shapeKeyFor(text, variant, face);
    const auto found = shaped.find(key);

    if (found != shaped.end())
        return found->second;

    const auto& source = faces[face].source;
    const auto scale = source->scale() > 0.f ? source->scale() : 1.f;
    const auto run = source->shape(text, variant);
    const auto startingGeneration = atlasGeneration;

    auto result = ShapedText {};
    result.advance = run.advance / scale;

    for (const auto& placed: run.glyphs)
        result.glyphs.add({glyph(placed.key, variant, face),
                           placed.key,
                           {placed.x / scale, -placed.y / scale},
                           placed.cluster});

    const auto someSlotsWereCleared = atlasGeneration != startingGeneration;

    if (someSlotsWereCleared)
        return result;

    if ((int) shaped.size() >= maxShapedStrings)
        shaped.clear();

    shaped.emplace(std::move(key), result);

    return result;
}

GlyphSlot GlyphAtlas::insert(
    GlyphKey key, const FontVariant& variant, int face, int phase, TextTone tone)
{
    const auto& source = faces[face].source;
    const auto phases = static_cast<float>(subpixelGrid(face).phases);
    const auto request = RasterRequest {static_cast<float>(phase) / phases, tone};
    const auto bitmap = source->rasterize(key, variant, request);

    if (!bitmap.valid)
        return {};

    if (bitmap.format == GlyphFormat::Color
        && (phase != 0 || tone != TextTone::Dark))
        return glyph(key, variant, face);

    const auto scale = source->scale() > 0.f ? source->scale() : 1.f;

    auto slot = GlyphSlot {};
    slot.valid = true;
    slot.format = bitmap.format;
    slot.advance = bitmap.advance / scale;
    slot.offset = {bitmap.bearingX / scale, -bitmap.bearingY / scale};

    if (bitmap.isEmpty())
    {
        slot.empty = true;
        return slot;
    }

    auto& page = pageFor(bitmap.format);
    const auto at = place(page, bitmap);

    if (!at)
        return {};

    page.blit(bitmap, *at);

    slot.src = {static_cast<float>(at->x),
                static_cast<float>(at->y),
                static_cast<float>(bitmap.width),
                static_cast<float>(bitmap.height)};

    return slot;
}

std::optional<PackedRect> GlyphAtlas::place(Page& page, const GlyphBitmap& bitmap)
{
    if (const auto placed = page.packer.add(bitmap.width, bitmap.height))
        return placed;

    growOrReset(page);

    return page.packer.add(bitmap.width, bitmap.height);
}

void GlyphAtlas::growOrReset(Page& page)
{
    if (page.size() < maxPageSize)
        page.grow(std::min(page.size() * 2, maxPageSize));
    else
        resetPage(page);
}

void GlyphAtlas::resetPage(Page& page)
{
    page.clear();

    std::erase_if(slots,
                  [&](const auto& entry)
                  { return entry.second.format == page.format; });
    shaped.clear();

    ++atlasGeneration;
}

void GlyphAtlas::dropEverything()
{
    maskPage.clear();
    colorPage.clear();
    slots.clear();
    shaped.clear();

    ++atlasGeneration;
}

void GlyphAtlas::commit()
{
    maskPage.upload();
    colorPage.upload();
}

GPU::Texture& GlyphAtlas::maskTexture()
{
    return maskPage.uploadedTexture();
}

GPU::Texture& GlyphAtlas::colorTexture()
{
    return colorPage.uploadedTexture();
}

GlyphAtlas::FaceFactory rasterizerFaceFactory()
{
    return [](const FontRequest& request)
    { return OwningPointer<GlyphSource> {makeOwned<GlyphRasterizer>(request)}; };
}
} // namespace eacp::Text
