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
constexpr int maxShapedStrings = 16384;
constexpr int maxPhasesPerPixel = 16;
} // namespace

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

void GlyphAtlas::Page::leaveTextureToItsReaders()
{
    if (texture.use_count() > 1)
        texture.reset();
}

GlyphAtlas::GlyphAtlas(FaceFactory factoryToUse,
                       const FontRequest& defaultFace,
                       int initialSize,
                       int maxSize)
    : factory(std::move(factoryToUse))
    , deviceScale(defaultFace.scale > 0.f ? defaultFace.scale : 1.f)
    , engine(defaultFace.engine)
    , atlasSize(std::max(initialSize, 64))
    , maxAtlasSize(std::max(maxSize, std::max(initialSize, 64)))
    , maskPacker(atlasSize, atlasSize, glyphPadding)
    , colorPacker(atlasSize, atlasSize, glyphPadding)
{
    resizePage(maskPage, atlasSize, 1);
    resizePage(colorPage, atlasSize, 4);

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
    request.engine = engine;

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
    return maskPacker.occupancy();
}

void GlyphAtlas::setScale(float newScale)
{
    const auto scale = newScale > 0.f ? newScale : 1.f;

    if (scale == deviceScale)
        return;

    deviceScale = scale;
    rebuildFaces();
}

void GlyphAtlas::setGlyphEngine(GlyphEngine newEngine)
{
    if (newEngine == engine)
        return;

    engine = newEngine;
    rebuildFaces();
}

void GlyphAtlas::rebuildFaces()
{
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

    auto pixels = source->metrics(variant);
    const auto scale = source->scale() > 0.f ? source->scale() : 1.f;

    return {pixels.ascent / scale,
            pixels.descent / scale,
            pixels.leading / scale,
            pixels.advance / scale};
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

    auto result = ShapedText {};
    result.advance = run.advance / scale;

    for (const auto& placed: run.glyphs)
        result.glyphs.add({glyph(placed.key, variant, face),
                           placed.key,
                           {placed.x / scale, -placed.y / scale},
                           placed.cluster});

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

    const auto colored = bitmap.format == GlyphFormat::Color;
    auto& page = colored ? colorPage : maskPage;
    auto& packer = colored ? colorPacker : maskPacker;
    const auto stride = bytesPerPixel(bitmap.format);

    auto at = PackedRect {};

    if (!place(packer, bitmap, at))
        return {};

    blit(page, bitmap, at, stride);

    slot.src = {static_cast<float>(at.x),
                static_cast<float>(at.y),
                static_cast<float>(bitmap.width),
                static_cast<float>(bitmap.height)};

    return slot;
}

bool GlyphAtlas::place(ShelfPacker& packer,
                       const GlyphBitmap& bitmap,
                       PackedRect& out)
{
    if (const auto placed = packer.add(bitmap.width, bitmap.height))
    {
        out = *placed;
        return true;
    }

    growOrReset();

    if (const auto placed = packer.add(bitmap.width, bitmap.height))
    {
        out = *placed;
        return true;
    }

    return false;
}

void GlyphAtlas::growOrReset()
{
    if (atlasSize < maxAtlasSize)
    {
        const auto newSize = std::min(atlasSize * 2, maxAtlasSize);

        resizePage(maskPage, newSize, 1);
        resizePage(colorPage, newSize, 4);

        maskPacker.grow(newSize, newSize);
        colorPacker.grow(newSize, newSize);

        atlasSize = newSize;
        return;
    }

    dropEverything();
}

void GlyphAtlas::dropEverything()
{
    maskPacker.clear();
    colorPacker.clear();
    slots.clear();
    shaped.clear();

    maskPage.pixels.fill(std::uint8_t {0});
    colorPage.pixels.fill(std::uint8_t {0});

    maskPage.leaveTextureToItsReaders();
    colorPage.leaveTextureToItsReaders();

    maskPage.needsFullUpload = true;
    colorPage.needsFullUpload = true;
    maskPage.clearDirty();
    colorPage.clearDirty();

    ++atlasGeneration;
}

void GlyphAtlas::resizePage(Page& page, int newSize, int stride)
{
    const auto oldSize = atlasSize;
    auto resized = Vector<std::uint8_t>(newSize * newSize * stride);

    if (!page.pixels.empty() && oldSize > 0 && oldSize <= newSize)
    {
        const auto oldRow = oldSize * stride;
        const auto newRow = newSize * stride;

        for (auto y = 0; y < oldSize; ++y)
            std::memcpy(&resized[y * newRow],
                        &page.pixels[y * oldRow],
                        (std::size_t) oldRow);
    }

    page.pixels = std::move(resized);

    page.texture.reset();
    page.needsFullUpload = true;
    page.clearDirty();
}

void GlyphAtlas::blit(Page& page,
                      const GlyphBitmap& bitmap,
                      const PackedRect& at,
                      int stride)
{
    const auto sourceRow = bitmap.bytesPerRow();

    for (auto y = 0; y < bitmap.height; ++y)
    {
        const auto destOffset = ((at.y + y) * atlasSize + at.x) * stride;

        std::memcpy(&page.pixels[destOffset],
                    &bitmap.pixels[y * sourceRow],
                    (std::size_t) sourceRow);
    }

    page.markDirty(at.x, at.y, bitmap.width, bitmap.height);
}

void GlyphAtlas::uploadPage(Page& page, GPU::TextureFormat format, int stride)
{
    if (!page.texture)
    {
        auto descriptor = GPU::TextureDescriptor {};
        descriptor.width = atlasSize;
        descriptor.height = atlasSize;
        descriptor.format = format;

        page.texture = std::make_shared<GPU::Texture>(
            GPU::Device::shared().makeTexture(descriptor, page.pixels.data()));

        page.needsFullUpload = false;
        page.clearDirty();
        return;
    }

    if (page.needsFullUpload)
    {
        page.texture->update(page.pixels.data());
        page.needsFullUpload = false;
        page.clearDirty();
        return;
    }

    if (!page.dirty)
        return;

    const auto x = page.dirtyLeft;
    const auto y = page.dirtyTop;
    const auto width = page.dirtyRight - page.dirtyLeft;
    const auto height = page.dirtyBottom - page.dirtyTop;

    const auto rowBytes = atlasSize * stride;
    const auto* start = &page.pixels[y * rowBytes + x * stride];

    page.texture->update({static_cast<float>(x),
                          static_cast<float>(y),
                          static_cast<float>(width),
                          static_cast<float>(height)},
                         start,
                         rowBytes);

    page.clearDirty();
}

void GlyphAtlas::commit()
{
    uploadPage(maskPage, GPU::TextureFormat::R8Unorm, 1);
    uploadPage(colorPage, GPU::TextureFormat::RGBA8Unorm, 4);
}

GPU::Texture& GlyphAtlas::maskTexture()
{
    if (!maskPage.texture)
        commit();

    return *maskPage.texture;
}

GPU::Texture& GlyphAtlas::colorTexture()
{
    if (!colorPage.texture)
        commit();

    return *colorPage.texture;
}

std::shared_ptr<const GPU::Texture> GlyphAtlas::shareTexture(GlyphFormat format)
{
    commit();

    return format == GlyphFormat::Color ? colorPage.texture : maskPage.texture;
}

GlyphAtlas::FaceFactory rasterizerFaceFactory()
{
    return [](const FontRequest& request)
    { return OwningPointer<GlyphSource> {makeOwned<GlyphRasterizer>(request)}; };
}
} // namespace eacp::Text
