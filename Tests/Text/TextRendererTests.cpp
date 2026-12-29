#include "Common.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

// TextRenderer: the layout loop, and above all where a glyph lands.
//
// A glyph is snapped to a whole device pixel and rasterized at the fraction
// the pen fell short of it, so that every texel lands on a pixel of its own
// and the linear sampler has nothing to blend. The snap is arithmetic and
// tested as such; that it reaches the frame is tested by drawing the same
// glyph at pens that snap alike and reading back identical pixels, and at
// pens that snap apart and reading back the difference.
//
// The rendering tests self-skip without a GPU device or a resolvable font.

using namespace nano;
using namespace eacp;
using namespace eacp::Text;

namespace
{
constexpr auto snapViewWidth = 96.f;
constexpr auto snapViewHeight = 64.f;

bool fontAvailable()
{
    auto request =
        FontRequest {.family = defaultMonospaceFamily(), .pointSize = 24.f};

    return GlyphRasterizer {request}.isValid();
}

// Draws one "H" with its pen where the test puts it, at whatever scale the
// view is rendered at.
struct SnapView final : GPU::GPUView
{
    SnapView()
    {
        setSampleCount(1);
        setBounds({0.f, 0.f, snapViewWidth, snapViewHeight});
    }

    void render(GPU::Frame& frame) override
    {
        auto pass = frame.beginPass(
            {{background.r, background.g, background.b, background.a}});

        text.setViewport({snapViewWidth, snapViewHeight}, backingScale());
        text.begin();

        if (replayOffset)
            replayShifted(*replayOffset);
        else
            text.draw("H", pen, colour);

        text.flush(pass);
    }

    void replayShifted(Graphics::Point offset)
    {
        auto glyphs = Vector<PlacedGlyph> {};
        text.layoutInto(glyphs, "H", pen, text.getFont());

        for (auto& glyph: glyphs)
            text.drawGlyph(glyph, colour, offset);
    }

    TextRenderer text {24.f, defaultMonospaceFamily()};
    std::optional<Graphics::Point> replayOffset;
    Graphics::Point pen {8.f, 40.f};
    Graphics::Color background = Graphics::Color::black();
    Graphics::Color colour = Graphics::Color::white();
};

std::optional<Graphics::Image>
    render(Graphics::Point pen,
           float scale = 1.f,
           bool darkOnLight = false,
           std::optional<Graphics::Point> replayOffset = std::nullopt)
{
    if (!GPU::Device::shared().isValid() || !fontAvailable())
        return std::nullopt;

    auto view = SnapView {};
    view.pen = pen;
    view.replayOffset = replayOffset;

    if (darkOnLight)
    {
        view.background = Graphics::Color::white();
        view.colour = Graphics::Color::black();
    }

    auto image = view.renderToImage(scale);

    if (!image.isValid())
        return std::nullopt;

    return image;
}

// How far the pixels moved from the background towards the text.
float ink(const Graphics::Image& image, bool darkOnLight = false)
{
    auto total = 0.f;

    for (auto y = 0; y < image.height(); ++y)
        for (auto x = 0; x < image.width(); ++x)
            total += darkOnLight ? 1.f - image.at(x, y).r : image.at(x, y).r;

    return total;
}

// Whether `b` is `a` moved down by `rows` pixels, the rows that scrolled in
// being black; with no rows, whether the two are the same picture.
bool sameShiftedDown(const Graphics::Image& a,
                     const Graphics::Image& b,
                     int rows = 0)
{
    if (a.width() != b.width() || a.height() != b.height())
        return false;

    for (auto y = 0; y < b.height(); ++y)
        for (auto x = 0; x < b.width(); ++x)
        {
            const auto expected = y - rows >= 0 ? a.at(x, y - rows).r : 0.f;

            if (!Maths::nearlyEqual(expected, b.at(x, y).r, 0.02f))
                return false;
        }

    return true;
}
} // namespace

auto tSnapPenRoundsToPixelsAndPhases =
    test("TextRenderer/snapPenRoundsToPixelsAndPhases") = []
{
    auto snapped = snapPen({10.f, 20.f}, 1.f);
    check(snapped.x == 10 && snapped.y == 20 && snapped.phase == 0);

    // A third of a pixel is nearest the quarter; six tenths the half.
    snapped = snapPen({10.3f, 20.6f}, 1.f);
    check(snapped.x == 10 && snapped.phase == 1);
    check(snapped.y == 21);

    snapped = snapPen({10.6f, 20.4f}, 1.f);
    check(snapped.x == 10 && snapped.phase == 2);
    check(snapped.y == 20);

    // Nine tenths rounds up to the next pixel's own phase, never to a fifth.
    snapped = snapPen({10.9f, 0.f}, 1.f);
    check(snapped.x == 11 && snapped.phase == 0);

    // A negative pen falls in the pixel below it, the way a positive one does.
    snapped = snapPen({-0.3f, -0.6f}, 1.f);
    check(snapped.x == -1 && snapped.phase == 3);
    check(snapped.y == -1);
};

// CoreGraphics takes the phase to the left of the pen, and lets one a hair
// short of the next phase have it.
auto tSnapPenFloorsToPhases = test("TextRenderer/snapPenFloorsOnAFlooringGrid") = []
{
    const auto snappedTo = [](float x, int phases)
    { return snapPen({x, 0.f}, 1.f, {phases, true}); };

    const auto lands = [&](float x, int phases, int pixel, int phase)
    {
        const auto snapped = snappedTo(x, phases);

        return snapped.x == pixel && snapped.phase == phase;
    };

    check(lands(10.f, 3, 10, 0));
    check(lands(10.32f, 3, 10, 0));
    check(lands(10.34f, 3, 10, 1));
    check(lands(10.99f, 3, 10, 2));
    check(lands(10.9995f, 3, 11, 0));
    check(lands(10.99f, 1, 10, 0));
    check(lands(10.79f, 5, 10, 3));
    check(lands(10.81f, 5, 10, 4));
    check(lands(-0.3f, 2, -1, 1));
};

auto tSubpixelGridFollowsThePlatform =
    test("TextRenderer/theSubpixelGridFollowsThePixelSizeOnApple") = []
{
    const auto phasesAt = [](float pointSize, float scale)
    {
        const auto rasterizer = GlyphRasterizer {{.family = defaultMonospaceFamily(),
                                                  .pointSize = pointSize,
                                                  .scale = scale}};

        return rasterizer.subpixelGrid().phases;
    };

    if constexpr (Platform::isApple())
    {
        check(phasesAt(2.f, 1.f) == 5);
        check(phasesAt(8.25f, 1.f) == 5);
        check(phasesAt(8.5f, 1.f) == 4);
        check(phasesAt(11.25f, 1.f) == 3);
        check(phasesAt(16.5f, 1.f) == 3);
        check(phasesAt(16.75f, 1.f) == 2);
        check(phasesAt(16.f, 2.f) == 2);
        check(phasesAt(33.5f, 1.f) == 1);
    }
    else
    {
        check(phasesAt(8.f, 1.f) == subpixelPhases);
        check(phasesAt(40.f, 1.f) == subpixelPhases);
    }
};

// The snap is in device pixels, not points: at 2x a point is two pixels, so
// 10.3 points is pixel 20 and six tenths of it.
auto tSnapPenWorksInDevicePixels =
    test("TextRenderer/snapPenWorksInDevicePixels") = []
{
    const auto snapped = snapPen({10.3f, 20.6f}, 2.f);

    check(snapped.x == 20 && snapped.phase == 2);
    check(snapped.y == 41);
};

// A recorded glyph names its pen and its glyph rather than texels, so the
// atlas can be asked for the right phase once the pen is final -- and a
// recording made at one scale still draws after the atlas was rebuilt for
// another.
auto tRecordedGlyphNamesItsPen =
    test("TextRenderer/recordedGlyphNamesItsPenAndGlyph") = []
{
    if (!fontAvailable())
        return;

    auto text = TextRenderer {24.f, defaultMonospaceFamily()};
    text.setViewport({100.f, 100.f}, 2.f);

    auto glyphs = Vector<PlacedGlyph> {};
    const auto advance =
        text.layoutInto(glyphs, "AB", {10.3f, 20.6f}, text.getFont());

    check(advance > 0.f);
    check(glyphs.size() == 2);
    check(glyphs[0].pen.x == 10.3f);
    check(glyphs[0].pen.y == 20.6f);
    check(glyphs[1].pen.x > glyphs[0].pen.x);
    check(glyphs[0].face == 0);
    check(!glyphs[0].colored);
    check(glyphs[0].destination.w > 0.f);
    check(glyphs[0].destination.x >= glyphs[0].pen.x - 2.f);
    check(glyphs[0].destination.bottom() > glyphs[0].destination.y);
};

// A cached layout replayed with an offset is snapped where it lands: the same
// pixels as the string laid out there, a fraction of a pixel included.
auto tReplayOffsetSnapsWhereItLands =
    test("TextRenderer/aReplayedGlyphMovedByAnOffsetDrawsAsLaidOutThere") = []
{
    const auto direct = render({8.25f, 40.5f});
    const auto replayed =
        render({5.f, 30.f}, 1.f, false, Graphics::Point {3.25f, 10.5f});
    const auto unshifted = render({5.f, 30.f}, 1.f, false, Graphics::Point {});

    if (!direct || !replayed || !unshifted)
        return;

    check(ink(*direct) > 1.f);
    check(sameShiftedDown(*direct, *replayed));
    check(!sameShiftedDown(*direct, *unshifted));
};

auto tPensThatSnapAlikeDrawAlike =
    test("TextRenderer/pensThatSnapAlikeDrawAlike") = []
{
    const auto a = render({8.f, 40.f});
    const auto b = render({8.1f, 40.4f});

    if (!a || !b)
        return;

    check(ink(*a) > 1.f);
    check(sameShiftedDown(*a, *b));
};

// Six tenths of a pixel down is the next pixel row, exactly: the picture
// moves by a whole row and is otherwise the same, blurred by nothing.
auto tFractionalBaselineLandsOnARow =
    test("TextRenderer/fractionalBaselineLandsOnAWholeRow") = []
{
    const auto a = render({8.f, 40.f});
    const auto b = render({8.f, 40.6f});

    if (!a || !b)
        return;

    check(!sameShiftedDown(*a, *b));
    check(sameShiftedDown(*a, *b, 1));
};

// Half a pixel along the line is a glyph of its own -- the same outline
// rasterized at the other phase, so the ink is the same and the pixels are
// not.
auto tQuarterPixelsAreGlyphsOfTheirOwn =
    test("TextRenderer/halfAPixelAlongTheLineIsAnotherPhase") = []
{
    const auto a = render({8.f, 40.f});
    const auto b = render({8.5f, 40.f});

    if (!a || !b)
        return;

    check(!sameShiftedDown(*a, *b));
    check(Maths::nearlyEqual(ink(*a), ink(*b), ink(*a) * 0.15f));
};

// At 2x the snap is to device rows: 40.2 points is row 80.4, which is row 80
// like 40.0 is, and 40.3 points is row 80.6, which is row 81.
auto tSnapsAtTheDeviceScale = test("TextRenderer/snapsToDeviceRowsAtTwoX") = []
{
    const auto a = render({8.f, 40.f}, 2.f);
    const auto same = render({8.f, 40.2f}, 2.f);
    const auto next = render({8.f, 40.3f}, 2.f);

    if (!a || !same || !next)
        return;

    check(a->width() == (int) snapViewWidth * 2);
    check(sameShiftedDown(*a, *same));
    check(sameShiftedDown(*a, *next, 1));
};

// The platform thickens light text more than dark, so the same glyph in
// white on black has at least the ink of black on white -- and on Apple
// visibly more, the mask for each having been drawn in its own lightness.
// The blend itself is symmetric, so the difference is the masks'.
auto tDarkTextIsNoHeavier =
    test("TextRenderer/darkTextOnLightIsNoHeavierThanLightOnDark") = []
{
    const auto light = render({8.f, 40.f});
    const auto dark = render({8.f, 40.f}, 1.f, true);

    if (!light || !dark)
        return;

    const auto lightInk = ink(*light);
    const auto darkInk = ink(*dark, true);

    check(darkInk > 1.f);
    check(lightInk >= darkInk * 0.98f);

    if constexpr (Platform::isApple())
        check(lightInk > darkInk * 1.03f);
};

namespace
{
constexpr const char* proportionalMeasuringFamily()
{
    if constexpr (Platform::isWindows())
        return "Segoe UI";

    if constexpr (Platform::isLinux() || Platform::isWeb())
        return "DejaVu Sans";

    if constexpr (Platform::isAndroid())
        return "sans-serif";

    return "Helvetica Neue";
}

bool familyResolves(const char* family)
{
    auto request = FontRequest {.family = family, .pointSize = 15.f};

    return GlyphRasterizer {request}.isValid();
}

float measuredAt(float scale, const char* family)
{
    auto text = TextRenderer {15.f, family};
    text.setViewport({320.f, 240.f}, scale);

    return text.measure("Tap the cow to start, drag to look around");
}
} // namespace

// Layout is in points, so a width must not move with the pixels the atlas is
// rasterized at - a footer that wraps at one render scale and fits at another
// is the bug. 2.625 is a 420 dpi phone and 1.3125 is it at render scale 0.5.
auto tMeasureIsScaleIndependent =
    test("TextRenderer/measureIsTheSameAtEveryScale") = []
{
    for (const auto* family:
         {defaultMonospaceFamily(), proportionalMeasuringFamily()})
    {
        if (!familyResolves(family))
            continue;

        const auto reference = measuredAt(1.f, family);

        check(reference > 0.f);

        for (auto scale: {2.f, 2.f * 0.5f, 2.625f, 2.625f * 0.5f, 3.f * 0.25f})
        {
            const auto width = measuredAt(scale, family);

            check(
                Maths::nearlyEqual(width, reference, reference * 0.002f),
                Strings::format("{} measured {} points at scale {} against {} at 1",
                                family,
                                width,
                                scale,
                                reference));
        }
    }
};

namespace
{
constexpr auto spacingViewWidth = 256.f;
constexpr auto spacingViewHeight = 64.f;

Font spacedFont(float spacing)
{
    auto font = Font {defaultMonospaceFamily(), 24.f};
    font.letterSpacing = spacing;

    return font;
}

bool isNear(float a, float b, float tolerance = 0.01f)
{
    return Maths::nearlyEqual(a, b, tolerance);
}

// Draws one string in whatever font the test sets, the pen at a fixed place.
struct SpacingView final : GPU::GPUView
{
    SpacingView()
    {
        setSampleCount(1);
        setBounds({0.f, 0.f, spacingViewWidth, spacingViewHeight});
    }

    void render(GPU::Frame& frame) override
    {
        auto pass = frame.beginPass({{0.f, 0.f, 0.f, 1.f}});

        text.setViewport({spacingViewWidth, spacingViewHeight}, backingScale());
        text.begin();
        text.draw(string, {16.f, 44.f}, Graphics::Color::white(), font);
        text.flush(pass);
    }

    TextRenderer text;
    std::string string;
    Font font;
};

// The first and last columns carrying ink, or {-1, -1} for none.
std::pair<int, int> inkColumns(const Graphics::Image& image)
{
    auto first = -1;
    auto last = -1;

    for (auto x = 0; x < image.width(); ++x)
        for (auto y = 0; y < image.height(); ++y)
            if (image.at(x, y).r > 0.35f)
            {
                if (first < 0)
                    first = x;

                last = x;
                break;
            }

    return {first, last};
}
} // namespace

// Tracking goes between characters and not after the last, so n of them grow
// by n - 1 spacings -- what Clay and CSS lay a line out with. Negative tightens
// by the same rule.
auto tLetterSpacingGrowsTheAdvance =
    test("TextRenderer/letterSpacingGrowsTheAdvanceByOneLessThanTheCount") = []
{
    if (!fontAvailable())
        return;

    auto text = TextRenderer {};

    for (const auto* string: {"HHHH", "Hello, world", "AV"})
    {
        const auto count = (float) std::string_view {string}.size();
        const auto plain = text.measure(string, spacedFont(0.f));

        for (auto spacing: {3.f, 0.5f, -1.f})
        {
            const auto spaced = text.measure(string, spacedFont(spacing));

            check(isNear(spaced, plain + spacing * (count - 1.f)),
                  Strings::format("{} measured {} at spacing {} against {} unspaced",
                                  string,
                                  spaced,
                                  spacing,
                                  plain));
        }
    }

    // One character has nothing to space from, and nothing has no width.
    check(isNear(text.measure("H", spacedFont(5.f)),
                 text.measure("H", spacedFont(0.f))));
    check(text.measure("", spacedFont(5.f)) == 0.f);
};

// A base and its combining mark are one cluster, so the mark stays on its
// base rather than being pushed a spacing away from it.
auto tLetterSpacingKeepsMarksOnTheirBase =
    test("TextRenderer/letterSpacingKeepsACombiningMarkOnItsBase") = []
{
    if (!fontAvailable())
        return;

    auto text = TextRenderer {};

    // e, COMBINING ACUTE ACCENT, e: three characters in two clusters.
    const auto string = utf8Of({U'e', 0x0301, U'e'});
    const auto plain = text.measure(string, spacedFont(0.f));
    const auto spaced = text.measure(string, spacedFont(4.f));

    check(isNear(spaced, plain + 4.f),
          Strings::format("grew by {}, not one spacing", spaced - plain));
};

// Measuring, laying out and drawing are one walk, so the spacing reaches all
// three alike: every pen moves right by its index times the spacing, and the
// advance layoutInto hands back is the one measure reports.
auto tLetterSpacingMovesEveryPen =
    test("TextRenderer/letterSpacingMovesEachPenByItsIndex") = []
{
    if (!fontAvailable())
        return;

    auto text = TextRenderer {};
    text.setViewport({200.f, 100.f}, 2.f);

    auto plain = Vector<PlacedGlyph> {};
    auto spaced = Vector<PlacedGlyph> {};

    const auto plainAdvance =
        text.layoutInto(plain, "HHHH", {10.f, 40.f}, spacedFont(0.f));
    const auto spacedAdvance =
        text.layoutInto(spaced, "HHHH", {10.f, 40.f}, spacedFont(2.5f));

    check(plain.size() == 4 && spaced.size() == 4);
    check(isNear(spacedAdvance, plainAdvance + 7.5f));
    check(isNear(spacedAdvance, text.measure("HHHH", spacedFont(2.5f))));

    for (auto i = 0; i < std::min(plain.size(), spaced.size()); ++i)
    {
        check(isNear(spaced[i].pen.x, plain[i].pen.x + 2.5f * (float) i));
        check(spaced[i].pen.y == plain[i].pen.y);
        check(spaced[i].key == plain[i].key);
        check(isNear(spaced[i].destination.x - spaced[i].pen.x,
                     plain[i].destination.x - plain[i].pen.x));
    }
};

// Zero spacing is the layout there was before tracking existed, to the bit.
auto tZeroLetterSpacingChangesNothing =
    test("TextRenderer/zeroLetterSpacingIsTheUnspacedLayout") = []
{
    if (!fontAvailable())
        return;

    auto text = TextRenderer {24.f, defaultMonospaceFamily()};
    text.setViewport({200.f, 100.f}, 1.f);

    auto implicit = Vector<PlacedGlyph> {};
    auto explicitZero = Vector<PlacedGlyph> {};

    const auto a =
        text.layoutInto(implicit, "Hi there", {3.f, 30.f}, text.getFont());
    const auto b =
        text.layoutInto(explicitZero, "Hi there", {3.f, 30.f}, spacedFont(0.f));

    check(a == b);
    check(a == text.measure("Hi there"));
    check(implicit.size() == explicitZero.size());

    for (auto i = 0; i < std::min(implicit.size(), explicitZero.size()); ++i)
        check(implicit[i].pen.x == explicitZero[i].pen.x);
};

// Tracking lays a face out and is not a face of its own: a spaced font shares
// the unspaced one's face and its glyphs.
auto tLetterSpacingIsNotAFace = test("TextRenderer/letterSpacingIsNotAFace") = []
{
    check(sameFace(spacedFont(0.f), spacedFont(3.f)));
    check(spacedFont(0.f).variant() == spacedFont(3.f).variant());
};

// What is drawn is as wide as what is measured: the ink of a spaced string
// reaches exactly as much further right as the measurement says.
auto tSpacedInkMatchesTheMeasure =
    test("TextRenderer/spacedInkWidensByWhatMeasureSays") = []
{
    if (!GPU::Device::shared().isValid() || !fontAvailable())
        return;

    auto plainView = SpacingView {};
    auto spacedView = SpacingView {};

    plainView.string = spacedView.string = "HHHH";
    plainView.font = spacedFont(0.f);
    spacedView.font = spacedFont(6.f);

    const auto plain = plainView.renderToImage(1.f);
    const auto spaced = spacedView.renderToImage(1.f);

    if (!plain.isValid() || !spaced.isValid())
        return;

    const auto [plainLeft, plainRight] = inkColumns(plain);
    const auto [spacedLeft, spacedRight] = inkColumns(spaced);

    const auto measured = spacedView.text.measure("HHHH", spacedView.font)
                          - plainView.text.measure("HHHH", plainView.font);

    check(plainLeft >= 0 && spacedLeft >= 0);
    check(spacedLeft == plainLeft, "the first glyph does not move");
    check(isNear((float) (spacedRight - plainRight), measured, 1.f),
          Strings::format("ink widened by {} pixels against {} measured",
                          spacedRight - plainRight,
                          measured));
};

// Descent is the face's own, below the baseline and positive, and the three
// vertical metrics add up to the distance between baselines.
auto tDescentIsTheFaceMetric =
    test("TextRenderer/descentIsTheFontMetricsDescent") = []
{
    if (!fontAvailable())
        return;

    auto text = TextRenderer {};

    for (auto size: {11.f, 24.f, 40.f})
    {
        const auto font = Font {defaultMonospaceFamily(), size};
        const auto metrics = text.metrics(font);

        check(text.descent(font) == metrics.descent);
        check(text.ascent(font) == metrics.ascent);
        check(metrics.descent > 0.f);
        check(metrics.descent < metrics.ascent);
        check(metrics.leading >= 0.f);
        check(isNear(metrics.ascent + metrics.descent + metrics.leading,
                     text.lineHeight(font)));
    }

    // The default-font overloads report the default font.
    check(text.descent() == text.descent(text.getFont()));
    check(text.metrics().lineHeight() == text.lineHeight());
};

namespace
{
const auto maskedAlphabet =
    std::string {"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789"};

using MaskAtlas = std::shared_ptr<const GPU::Texture>;

struct DrawnMasks
{
    Vector<MaskAtlas> atlases;
    Vector<GlyphFormat> formats;
    Vector<Vector<GlyphMask>> lists;
};

DrawnMasks masksOf(TextRenderer& text, std::string_view string, float points)
{
    auto drawn = DrawnMasks {};
    auto placed = Vector<PlacedGlyph> {};
    const auto collect =
        [&](const MaskAtlas& atlas, GlyphFormat format, Span<const GlyphMask> masks)
    {
        auto list = Vector<GlyphMask> {};

        for (const auto& mask: masks)
            list.add(mask);

        drawn.atlases.add(atlas);
        drawn.formats.add(format);
        drawn.lists.add(list);
    };

    text.layoutInto(placed, string, {}, {defaultMonospaceFamily(), points});
    text.drawMasks(placed, Graphics::Color::black(), {}, collect);

    return drawn;
}

Vector<std::uint8_t> texelsOf(const GPU::Texture& texture, const GlyphMask& mask)
{
    const auto bytesPerTexel =
        texture.format() == GPU::TextureFormat::R8Unorm ? 1 : 4;
    auto texels = Vector<std::uint8_t>(mask.width * mask.height * bytesPerTexel);
    texture.read({(float) mask.sourceLeft,
                  (float) mask.sourceTop,
                  (float) mask.width,
                  (float) mask.height},
                 texels.data());

    return texels;
}
} // namespace

auto tMasksOutliveGrowth =
    test("TextRenderer/aHeldMaskAtlasKeepsItsTexelsThroughGrowthAndClearing") = []
{
    if (!GPU::Device::shared().isValid() || !fontAvailable())
        return;

    auto text = TextRenderer {};
    const auto small = masksOf(text, "A", 20.f);
    check(small.atlases.size() == 1);

    const auto& held = small.atlases[0];
    const auto& mask = small.lists[0][0];
    const auto before = texelsOf(*held, mask);
    check(std::any_of(before.begin(), before.end(), [](auto t) { return t > 0; }));

    const auto beside = masksOf(text, "B", 20.f);
    check(beside.atlases[0] == held, "room left keeps the texture");
    check(texelsOf(*held, mask) == before);

    const auto grown = masksOf(text, maskedAlphabet, 200.f);
    check(grown.atlases.size() == 1);
    check(grown.atlases[0] != held);
    check(grown.atlases[0]->width() > held->width());
    check(text.generation() == 0);
    check(texelsOf(*held, mask) == before);

    const auto& largest = grown.atlases[0];
    const auto& last = grown.lists[0].back();
    const auto lastBefore = texelsOf(*largest, last);

    for (auto points: {600.f, 610.f, 620.f})
        masksOf(text, maskedAlphabet, points);

    check(text.generation() > 0);
    check(texelsOf(*largest, last) == lastBefore);
};

auto tColourRuns = test("TextRenderer/colourGlyphsComeInRunsAndOutliveTheAtlas") = []
{
    if (!GPU::Device::shared().isValid() || !fontAvailable())
        return;

    auto text = TextRenderer {};
    const auto drawn = masksOf(text,
                               "ab\xF0\x9F\x98\x80\xF0\x9F\x98\x8E"
                               "c",
                               20.f);

    if (!drawn.formats.contains(GlyphFormat::Color))
    {
        LOG("[skipped] no colour emoji face on this machine");
        return;
    }

    check(drawn.formats
          == Vector<GlyphFormat> {
              GlyphFormat::Mask, GlyphFormat::Color, GlyphFormat::Mask});
    check(drawn.lists[0].size() == 2);
    check(drawn.lists[1].size() == 2);
    check(drawn.lists[2].size() == 1);
    check(drawn.atlases[0] == drawn.atlases[2]);
    check(drawn.atlases[1]->format() == GPU::TextureFormat::RGBA8Unorm);
    check(drawn.lists[0].back().left < drawn.lists[1][0].left);
    check(drawn.lists[1].back().left < drawn.lists[2][0].left);

    const auto& held = *drawn.atlases[1];
    const auto& emoji = drawn.lists[1][0];
    const auto before = texelsOf(held, emoji);

    for (auto points: {600.f, 610.f, 620.f})
        masksOf(text, maskedAlphabet, points);

    masksOf(text, "\xF0\x9F\x98\x8E", 20.f);

    check(text.generation() > 0);
    check(texelsOf(held, emoji) == before);
};

auto tMasksPastTheAtlas =
    test("TextRenderer/masksLargerThanTheAtlasAreDrawnInParts") = []
{
    if (!GPU::Device::shared().isValid() || !fontAvailable())
        return;

    auto text = TextRenderer {};
    const auto drawn = masksOf(text, maskedAlphabet, 1100.f);
    auto total = 0;
    auto lastLeft = -10000;

    for (const auto& list: drawn.lists)
    {
        total += list.size();

        for (const auto& mask: list)
        {
            check(mask.left > lastLeft, "in the string's order");
            lastLeft = mask.left;
        }
    }

    check(text.generation() > 0);
    check(drawn.lists.size() > 1);
    check(total == (int) maskedAlphabet.size());
};
