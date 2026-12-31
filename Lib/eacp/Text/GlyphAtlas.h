#pragma once

#include "GlyphRasterizer.h"
#include "ShelfPacker.h"

#include <eacp/GPU/Texture/Texture.h>
#include <eacp/Graphics/Primitives/Primitives.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace eacp::Text
{
struct GlyphSlot
{
    // Texels in the atlas texture of this slot's format.
    Graphics::Rect src;

    // Points from the pen to the bitmap's top-left, y downwards.
    Graphics::Point offset;

    // Points.
    float advance = 0.f;

    GlyphFormat format = GlyphFormat::Mask;

    // False when no face had the glyph.
    bool valid = false;

    // Valid with nothing to draw, such as a space; still step the pen.
    bool empty = false;
};

// pen is in points from the string's pen, y downwards. slot is phase 0.
struct ShapedSlot
{
    GlyphSlot slot;
    GlyphKey key;
    Graphics::Point pen;
    int cluster = 0;
};

// advance is in points.
struct ShapedText
{
    Vector<ShapedSlot> glyphs;
    float advance = 0.f;
};

// Caches glyphs of many faces in two GPU textures: R8Unorm masks, drawn
// tinted, and RGBA8 colour glyphs. See README.md.
class GlyphAtlas
{
public:
    using FaceFactory =
        std::function<OwningPointer<GlyphSource>(const FontRequest&)>;

    // defaultFace is face 0 and sets the scale.
    explicit GlyphAtlas(FaceFactory factoryToUse,
                        const FontRequest& defaultFace = {},
                        int initialSize = 512,
                        int maxSize = 4096);

    ~GlyphAtlas();

    GlyphAtlas(const GlyphAtlas&) = delete;
    GlyphAtlas& operator=(const GlyphAtlas&) = delete;

    // Sizes match within faceSizeTolerance. An index stays valid for the
    // atlas's lifetime, across scale changes.
    int findOrAddFace(const std::string& family, float pointSize);

    int findOrAddFace(const Font& font);

    int faceCount() const;

    ShapedText
        shape(std::string_view text, const FontVariant& variant, int face = 0);

    SubpixelGrid subpixelGrid(int face = 0) const;

    // phase is 0 to the face's subpixelGrid().phases - 1. An out-of-range face
    // draws nothing.
    GlyphSlot glyph(GlyphKey key,
                    const FontVariant& variant,
                    int face = 0,
                    int phase = 0,
                    TextTone tone = TextTone::Dark);

    GlyphSlot glyph(char32_t codepoint, FontStyle style, int face = 0);

    // In points.
    FontMetrics metrics(const FontVariant& variant, int face = 0) const;
    FontMetrics metrics(FontStyle style = FontStyle::Regular, int face = 0) const;

    // In points. font is the GlyphKey::font of a glyph shaped in face.
    FaceMetrics
        faceMetrics(int font, const FontVariant& variant, int face = 0) const;

    constexpr float scale() const { return deviceScale; }

    // Device pixels per point. A change clears the atlas; face indices survive.
    void setScale(float newScale);

    // Once per frame, after the frame's glyphs are requested and before the
    // first draw that samples them.
    void commit();

    GPU::Texture& maskTexture();
    GPU::Texture& colorTexture();

    // Bumped when either page is cleared: every slot handed out has to be
    // requested again.
    constexpr std::uint32_t generation() const { return atlasGeneration; }

    // Texels along one side of the format's texture. The two differ, and each
    // is 0 until its first glyph.
    int size(GlyphFormat format = GlyphFormat::Mask) const;
    float occupancy() const;

private:
    GlyphSlot insert(GlyphKey key,
                     const FontVariant& variant,
                     int face,
                     int phase,
                     TextTone tone);
    void dropEverything();

    OwningPointer<GlyphSource> makeSource(const std::string& family,
                                          float pointSize) const;

    static std::uint64_t keyFor(GlyphKey key,
                                const FontVariant& variant,
                                int face,
                                int phase,
                                TextTone tone);
    static std::string
        shapeKeyFor(std::string_view text, const FontVariant& variant, int face);

    struct Face
    {
        std::string family;
        float pointSize = 0.f;
        OwningPointer<GlyphSource> source;
    };

    FaceFactory factory;
    Vector<Face> faces;

    float deviceScale = 1.f;

    int maxPageSize = 0;
    std::uint32_t atlasGeneration = 0;

    std::unordered_map<std::uint64_t, GlyphSlot> slots;
    std::unordered_map<std::string, ShapedText> shaped;

    struct Page
    {
        Page(GlyphFormat formatToUse, int size);

        int size() const { return packer.width(); }
        int bytesPerRow() const { return size() * bytesPerPixel(format); }

        void allocate();
        void grow(int newSize);
        void clear();
        void blit(const GlyphBitmap& bitmap, const PackedRect& at);
        void upload();
        GPU::Texture& uploadedTexture();

        GlyphFormat format;
        ShelfPacker packer;

        // Empty until the first glyph.
        Vector<std::uint8_t> pixels;
        std::optional<GPU::Texture> texture;

        int dirtyLeft = 0;
        int dirtyTop = 0;
        int dirtyRight = 0;
        int dirtyBottom = 0;
        bool dirty = false;
        bool needsFullUpload = true;

        void markDirty(int x, int y, int width, int height);
        void clearDirty();
    };

    Page maskPage;
    Page colorPage;

    Page& pageFor(GlyphFormat format);
    std::optional<PackedRect> place(Page& page, const GlyphBitmap& bitmap);
    void growOrReset(Page& page);
    void resetPage(Page& page);
};

// One GlyphRasterizer per face.
GlyphAtlas::FaceFactory rasterizerFaceFactory();
} // namespace eacp::Text
