#include "Common.h"
#include <eacp/TestSupport/Pixels.h>

#include <eacp/Sprites/Sprites.h>

#include <cmath>
#include <set>

using namespace eacp::Testing;

// GlyphRenderer: the piece that makes a GlyphAtlas drawable.
//
// The case that matters most is the one that motivated it. The mask atlas is
// R8Unorm, which samples as (coverage, 0, 0, 1) — coverage in red, alpha
// pinned to 1. Drawn through a general sprite shader, which multiplies the
// sample by a tint, text comes out opaque red instead of tinted. So these tests
// assert on the *colour* that reaches the target, not merely that something was
// drawn.
//
// Self-skips without a GPU device or a resolvable font.

using namespace nano;
using namespace eacp;
using namespace eacp::Text;

namespace
{
constexpr auto viewSize = 128.f;

struct GlyphView final : GPU::GPUView
{
    GlyphView()
    {
        setSampleCount(1);
        setBounds({0.f, 0.f, viewSize, viewSize});
    }

    bool build()
    {
        auto request = FontRequest {
            .family = defaultMonospaceFamily(), .pointSize = 48.f, .scale = 1.f};

        // Built once to find out whether this machine can resolve the family at
        // all; the atlas makes its own, per face.
        if (!GlyphRasterizer {request}.isValid())
            return false;

        atlas = makeOwned<GlyphAtlas>(rasterizerFaceFactory(), request, 256, 1024);

        renderer.emplace();
        renderer->setViewportSize({viewSize, viewSize});

        return true;
    }

    void render(GPU::Frame& frame) override
    {
        auto pass = frame.beginPass({{0.f, 0.f, 0.f, 1.f}});

        if (!atlas || !renderer)
            return;

        const auto metrics = atlas->metrics();
        const auto glyph = atlas->glyph(codepoint, FontStyle::Regular);

        atlas->commit();

        if (!glyph.valid || glyph.empty)
            return;

        renderer->begin();
        renderer->add({8.f + glyph.offset.x,
                       metrics.ascent + glyph.offset.y,
                       glyph.src.w,
                       glyph.src.h},
                      glyph.src,
                      color,
                      glyph.format == GlyphFormat::Color);

        renderer->flush(pass, *atlas);
    }

    char32_t codepoint = U'M';
    Graphics::Color color = Graphics::Color::white();

    OwningPointer<GlyphAtlas> atlas;
    std::optional<GlyphRenderer> renderer;
};

// The brightest pixel, which for a glyph drawn on black is its own colour at
// full coverage.
Graphics::Color brightest(const Graphics::Image& image)
{
    auto best = Graphics::Color::black();
    auto bestSum = 0.f;

    for (auto y = 0; y < image.height(); ++y)
    {
        for (auto x = 0; x < image.width(); ++x)
        {
            const auto pixel = image.at(x, y);
            const auto sum = pixel.r + pixel.g + pixel.b;

            if (sum > bestSum)
            {
                bestSum = sum;
                best = pixel;
            }
        }
    }

    return best;
}

int glyphInkPixels(const Graphics::Image& image)
{
    return countPixels(
        image, [](const Graphics::Color& c) { return c.r + c.g + c.b > 0.3f; });
}
} // namespace

auto tDrawsAGlyph = test("GlyphRenderer/drawsAGlyphFromTheAtlas") = []
{
    if (!GPU::Device::shared().isValid())
        return;

    auto view = GlyphView {};

    if (!view.build())
        return;

    auto image = view.renderToImage(1.f);

    check(image.isValid());
    check(glyphInkPixels(image) > 20);
};

// The regression this class exists to prevent. A mask drawn through a general
// sprite shader arrives opaque red; drawn correctly it takes the colour asked
// for. Anything that reintroduces `sample * tint` fails here.
auto tMaskTakesTheRequestedColour =
    test("GlyphRenderer/maskGlyphsTakeTheRequestedColour") = []
{
    if (!GPU::Device::shared().isValid())
        return;

    auto view = GlyphView {};

    if (!view.build())
        return;

    // A colour no channel of a red-bug artefact could produce.
    view.color = {0.25f, 0.85f, 0.35f};

    auto image = view.renderToImage(1.f);
    check(image.isValid());

    const auto ink = brightest(image);

    check(ink.g > 0.5f); // the green it was asked for
    check(ink.r < ink.g); // and not the red an R8 sample would give
    check(ink.b < ink.g);
};

// Colour is per glyph, so a run of text can change colour mid-line without a
// separate draw call.
auto tColourIsPerGlyph =
    test("GlyphRenderer/differentColoursProduceDifferentPixels") = []
{
    if (!GPU::Device::shared().isValid())
        return;

    auto blue = GlyphView {};
    auto red = GlyphView {};

    if (!blue.build() || !red.build())
        return;

    blue.color = {0.2f, 0.3f, 0.9f};
    red.color = {0.9f, 0.3f, 0.2f};

    auto blueImage = blue.renderToImage(1.f);
    auto redImage = red.renderToImage(1.f);

    check(blueImage.isValid() && redImage.isValid());

    check(brightest(blueImage).b > brightest(blueImage).r);
    check(brightest(redImage).r > brightest(redImage).b);
};

// Coverage has to blend, or antialiased glyph edges punch holes in the
// background instead of easing into it.
auto tEdgesBlend = test("GlyphRenderer/antialiasedEdgesBlend") = []
{
    if (!GPU::Device::shared().isValid())
        return;

    auto view = GlyphView {};

    if (!view.build())
        return;

    view.color = Graphics::Color::white();

    auto image = view.renderToImage(1.f);
    check(image.isValid());

    // Partly covered pixels: neither background nor full coverage. Their
    // existence is what proves the alpha ramp survived to the target.
    auto isPartlyCovered = [](const Graphics::Color& c)
    { return c.r > 0.15f && c.r < 0.85f; };

    check(countPixels(image, isPartlyCovered) > 5);
};

auto tEmptyBatchDrawsNothing = test("GlyphRenderer/nothingQueuedDrawsNothing") = []
{
    if (!GPU::Device::shared().isValid())
        return;

    auto view = GlyphView {};

    if (!view.build())
        return;

    view.codepoint = U' '; // valid but empty, so nothing is queued

    auto image = view.renderToImage(1.f);

    check(image.isValid());
    check(glyphInkPixels(image) == 0);
};

namespace
{
constexpr auto tileSize = 8;
constexpr auto firstMaskTile = U'A';
constexpr auto firstColorTile = U'\U0001F600';

float shadeOf(char32_t codepoint)
{
    return (float) (40 + codepoint * 37 % 200) / 255.f;
}

// Solid tiles, each codepoint a shade of its own, so sampling the wrong place
// in the atlas changes the pixels.
struct TileSource final : GlyphSource
{
    FontMetrics metrics(const FontVariant&) const override { return {}; }
    float scale() const override { return 1.f; }
    ShapedRun shape(std::string_view, const FontVariant&) const override
    {
        return {};
    }

    GlyphBitmap rasterize(GlyphKey key,
                          const FontVariant&,
                          const RasterRequest&) const override
    {
        const auto shade = (std::uint8_t) std::lround(shadeOf(key.glyph) * 255.f);

        auto bitmap = GlyphBitmap {};
        bitmap.valid = true;
        bitmap.width = tileSize;
        bitmap.height = tileSize;

        if (key.glyph < firstColorTile)
        {
            bitmap.pixels.assign(tileSize * tileSize, shade);
            return bitmap;
        }

        bitmap.format = GlyphFormat::Color;

        for (auto pixel = 0; pixel < tileSize * tileSize; ++pixel)
            for (const auto channel: {0, (int) shade, 0, 255})
                bitmap.pixels.add((std::uint8_t) channel);

        return bitmap;
    }
};

struct TileView final : GPU::GPUView
{
    TileView()
    {
        setSampleCount(1);
        setBounds({0.f, 0.f, viewSize, viewSize});
        renderer.setViewportSize({viewSize, viewSize});
    }

    static GlyphSlot slotFor(GlyphAtlas& atlas, char32_t codepoint)
    {
        return atlas.glyph(GlyphKey {codepoint, 0}, {});
    }

    void pack(char32_t first, int count)
    {
        for (auto index = 0; index < count; ++index)
            slotFor(atlas, first + (char32_t) index);
    }

    void render(GPU::Frame& frame) override
    {
        auto pass = frame.beginPass({{0.f, 0.f, 0.f, 1.f}});

        renderer.begin();

        for (auto index = 0; index < shown.size(); ++index)
        {
            const auto slot = slotFor(atlas, shown[index]);

            renderer.add({(float) (index * tileSize), 0.f, tileSize, tileSize},
                         slot.src,
                         Graphics::Color::white(),
                         slot.format == GlyphFormat::Color);
        }

        atlas.commit();
        renderer.flush(pass, atlas);
    }

    void checkPixels()
    {
        const auto image = renderToImage(1.f);
        check(image.isValid());

        for (auto index = 0; index < shown.size(); ++index)
        {
            const auto shade = shadeOf(shown[index]);
            const auto expected = shown[index] < firstColorTile
                                      ? Graphics::Color {shade, shade, shade}
                                      : Graphics::Color {0.f, shade, 0.f};

            const auto left = index * tileSize;

            for (const auto x: {left + 1, left + tileSize - 2})
                for (const auto y: {1, tileSize - 2})
                    check(isNearColor(image.at(x, y), expected));
        }
    }

    Vector<char32_t> shown {firstMaskTile,
                            firstColorTile,
                            firstMaskTile + 1,
                            firstColorTile + 1,
                            firstMaskTile + 2};

    static OwningPointer<GlyphSource> makeTiles(const FontRequest&)
    {
        return OwningPointer<GlyphSource> {makeOwned<TileSource>()};
    }

    GlyphAtlas atlas {makeTiles, {}, 64, 128};
    GlyphRenderer renderer;
};
} // namespace

auto tPagesOfDifferentSizesDraw =
    test("GlyphRenderer/mixedGlyphsDrawTheSameAfterEitherPageGrowsOrClears") = []
{
    if (!GPU::Device::shared().isValid())
        return;

    constexpr auto growsAPage = 60;
    constexpr auto clearsAPage = 300;

    for (const auto fills: {firstMaskTile, firstColorTile})
    {
        auto view = TileView {};
        auto& atlas = view.atlas;

        const auto filled =
            fills == firstMaskTile ? GlyphFormat::Mask : GlyphFormat::Color;
        const auto other =
            fills == firstMaskTile ? GlyphFormat::Color : GlyphFormat::Mask;

        view.checkPixels();

        view.pack(fills, growsAPage);
        check(atlas.size(filled) == 128 && atlas.size(other) == 64);
        check(atlas.generation() == 0);
        view.checkPixels();

        view.pack(fills, clearsAPage);
        check(atlas.size(filled) == 128 && atlas.size(other) == 64);
        check(atlas.generation() > 0);
        view.checkPixels();
    }
};

auto tQueueTracksAdds =test("GlyphRenderer/queueCountsWhatWasAdded") = []
{
    auto renderer = GlyphRenderer {};

    renderer.begin();
    check(renderer.queuedGlyphs() == 0);

    renderer.add({0.f, 0.f, 10.f, 10.f},
                 {0.f, 0.f, 8.f, 8.f},
                 Graphics::Color::white(),
                 false);
    renderer.add({10.f, 0.f, 10.f, 10.f},
                 {0.f, 0.f, 8.f, 8.f},
                 Graphics::Color::white(),
                 true);

    check(renderer.queuedGlyphs() == 2);

    renderer.begin();
    check(renderer.queuedGlyphs() == 0);
};

// A degenerate destination is dropped rather than queued as a zero-area quad.
auto tSkipsEmptyRects = test("GlyphRenderer/emptyDestinationsAreSkipped") = []
{
    auto renderer = GlyphRenderer {};

    renderer.begin();
    renderer.add({0.f, 0.f, 0.f, 10.f},
                 {0.f, 0.f, 8.f, 8.f},
                 Graphics::Color::white(),
                 false);
    renderer.add({0.f, 0.f, 10.f, 0.f},
                 {0.f, 0.f, 8.f, 8.f},
                 Graphics::Color::white(),
                 false);

    check(renderer.queuedGlyphs() == 0);
};
