#include "Common.h"

#include <eacp/Core/Apple/CFRef.h>
#include <eacp/Core/Apple/CFStrings.h>

#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>

// Text against the same text drawn by CoreGraphics itself, which is what
// WKWebView draws with.

using namespace nano;
using namespace eacp;
using namespace eacp::Text;

namespace CoreGraphicsMatchTests
{
constexpr auto family = "Helvetica";
constexpr auto viewWidth = 400;
constexpr auto viewHeight = 48;
constexpr auto sampleLine = "The quick brown fox jumps over 13 lazy dogs, Wikipedia";
constexpr auto baselineY = 32.f;

// Out of 255: the GPU's blend and CoreGraphics' round a tinted pixel apart.
constexpr auto colourBlendRounding = 2;

struct LineView final : GPU::GPUView
{
    LineView()
    {
        setSampleCount(1);
        setBounds({0.f, 0.f, (float) viewWidth, (float) viewHeight});
    }

    void render(GPU::Frame& frame) override
    {
        auto pass = frame.beginPass({{1.f, 1.f, 1.f, 1.f}});

        text.setViewport({(float) viewWidth, (float) viewHeight}, backingScale());
        text.begin();
        text.draw(sampleLine, {penX, baselineY}, colour, font);
        text.flush(pass);
    }

    TextRenderer text;
    Font font;
    float penX = 0.f;
    Graphics::Color colour;
};

void smoothAsWebKitDoes(CGContextRef context)
{
    CGContextSetShouldAntialias(context, true);
    CGContextSetAllowsFontSmoothing(context, true);
    CGContextSetShouldSmoothFonts(context, true);
    CGContextSetAllowsFontSubpixelPositioning(context, true);
    CGContextSetShouldSubpixelPositionFonts(context, true);
    CGContextSetAllowsFontSubpixelQuantization(context, true);
    CGContextSetShouldSubpixelQuantizeFonts(context, true);
}

CFRef<CTFontRef> referenceFont(float size)
{
    auto name = Strings::toCFString(family);

    return {CTFontCreateWithName(name, size, nullptr)};
}

Vector<std::uint8_t>
    referenceLine(float pointSize, float penX, const Graphics::Color& colour, int scale)
{
    const auto width = viewWidth * scale;
    const auto height = viewHeight * scale;
    auto pixels = Vector<std::uint8_t>(width * height * 4);

    CFRef<CGColorSpaceRef> space(CGColorSpaceCreateWithName(kCGColorSpaceSRGB));
    CFRef<CGContextRef> context(CGBitmapContextCreate(pixels.data(),
                                                      (std::size_t) width,
                                                      (std::size_t) height,
                                                      8,
                                                      (std::size_t) width * 4,
                                                      space,
                                                      kCGImageAlphaNoneSkipLast));

    const CGFloat white[] = {1.0, 1.0, 1.0, 1.0};
    const CGFloat ink[] = {colour.r, colour.g, colour.b, 1.0};

    CGContextSetFillColorSpace(context, space);
    CGContextSetFillColor(context, white);
    CGContextFillRect(context, CGRectMake(0, 0, width, height));
    CGContextSetFillColor(context, ink);
    CGContextScaleCTM(context, scale, scale);
    smoothAsWebKitDoes(context);

    auto font = referenceFont(pointSize);
    auto string = Strings::toCFString(sampleLine);

    const void* keys[] = {kCTFontAttributeName,
                          kCTForegroundColorFromContextAttributeName};
    const void* values[] = {font.get(), kCFBooleanTrue};

    CFRef<CFDictionaryRef> attributes(
        CFDictionaryCreate(nullptr,
                           keys,
                           values,
                           2,
                           &kCFTypeDictionaryKeyCallBacks,
                           &kCFTypeDictionaryValueCallBacks));
    CFRef<CFAttributedStringRef> attributed(
        CFAttributedStringCreate(nullptr, string, attributes));
    CFRef<CTLineRef> line(CTLineCreateWithAttributedString(attributed));

    CGContextSetTextPosition(context, penX, viewHeight - baselineY);
    CTLineDraw(line, context);

    return pixels;
}

struct Difference
{
    int worst = 0;
    int pixels = 0;
};

Difference differenceOf(const Graphics::Image& image,
                        const Vector<std::uint8_t>& reference)
{
    auto result = Difference {};
    auto index = 0;

    for (auto y = 0; y < image.height(); ++y)
        for (auto x = 0; x < image.width(); ++x, index += 4)
        {
            const auto pixel = image.at(x, y);
            auto worst = 0;
            auto channel = 0;

            for (const auto value: {pixel.r, pixel.g, pixel.b})
                worst = std::max(worst,
                                 std::abs((int) std::lround(value * 255.f)
                                          - (int) reference[index + channel++]));

            result.worst = std::max(result.worst, worst);
            result.pixels += worst > 0 ? 1 : 0;
        }

    return result;
}

struct MaskCanvas
{
    static constexpr int size = 160;
    static constexpr int pen = 48;

    MaskCanvas()
        : pixels(size * size)
    {
    }

    int at(int x, int y) const
    {
        const auto inside = x >= 0 && y >= 0 && x < size && y < size;

        return inside ? pixels[y * size + x] : 0;
    }

    Vector<std::uint8_t> pixels;
};

MaskCanvas referenceMask(CTFontRef font, CGGlyph glyph, float shift, CGFloat ink)
{
    auto canvas = MaskCanvas {};
    CFRef<CGContextRef> context(CGBitmapContextCreate(canvas.pixels.data(),
                                                      MaskCanvas::size,
                                                      MaskCanvas::size,
                                                      8,
                                                      MaskCanvas::size,
                                                      nullptr,
                                                      kCGImageAlphaOnly));

    smoothAsWebKitDoes(context);
    CGContextSetRGBFillColor(context, ink, ink, ink, 1);

    const auto position =
        CGPointMake(MaskCanvas::pen + shift, MaskCanvas::size - MaskCanvas::pen);
    CTFontDrawGlyphs(font, &glyph, &position, 1, context);

    return canvas;
}

bool sameMask(const GlyphBitmap& bitmap, const MaskCanvas& reference)
{
    const auto left = MaskCanvas::pen + (int) bitmap.bearingX;
    const auto top = MaskCanvas::pen - (int) bitmap.bearingY;

    for (auto y = 0; y < MaskCanvas::size; ++y)
        for (auto x = 0; x < MaskCanvas::size; ++x)
        {
            const auto column = x - left;
            const auto row = y - top;
            const auto inside = column >= 0 && row >= 0 && column < bitmap.width
                                && row < bitmap.height;
            const auto coverage =
                inside ? (int) bitmap.pixels[row * bitmap.width + column] : 0;

            if (coverage != reference.at(x, y))
                return false;
        }

    return true;
}

auto tEveryMaskIsCoreGraphics =
    test("CoreGraphicsMatch/everyGlyphMaskIsTheOneCoreGraphicsPaints") = []
{
    struct Tone
    {
        TextTone tone;
        CGFloat ink;
    };

    constexpr auto characters =
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.,;:!?@#";

    for (const auto pixelSize: {7.f, 10.f, 14.f, 28.f, 32.f, 40.f, 48.f})
    {
        const auto rasterizer = GlyphRasterizer {
            {.family = family, .pointSize = pixelSize, .scale = 1.f}};

        if (!hasFamily(rasterizer, family))
            return;

        const auto font = referenceFont(pixelSize);
        const auto run = rasterizer.shape(characters, {});
        const auto phases = rasterizer.subpixelGrid().phases;
        auto different = 0;

        for (const auto& placed: run.glyphs)
            for (auto phase = 0; phase < phases; ++phase)
                for (const auto [tone, ink]: {Tone {TextTone::Dark, 0.0},
                                              Tone {TextTone::Middle, 0.5},
                                              Tone {TextTone::Light, 1.0}})
                {
                    const auto shift = (float) phase / (float) phases;
                    const auto mask =
                        rasterizer.rasterize(placed.key, {}, {shift, tone});
                    const auto reference = referenceMask(
                        font.get(), (CGGlyph) placed.key.glyph, shift, ink);

                    different += sameMask(mask, reference) ? 0 : 1;
                }

        check(different == 0,
              Strings::format("{} masks differ at {} px", different, pixelSize));
    }
};

auto tLinesMatchCoreGraphics =
    test("CoreGraphicsMatch/aLineOfTextIsTheOneCoreGraphicsDraws") = []
{
    constexpr auto scale = 2;

    if (!GPU::Device::shared().isValid()
        || !hasFamily(GlyphRasterizer {{.family = family}}, family))
        return;

    for (const auto pointSize: {14.f, 16.f, 24.f})
        for (const auto rgb: {0x000000u, 0x202122u, 0x3366ccu, 0x72777du, 0xc8ccd1u})
            for (const auto penX: {8.f, 8.3f, 8.71f})
            {
                auto view = LineView {};
                view.font = Font {family, pointSize};
                view.penX = penX;
                view.colour = Graphics::Color::fromRGB(rgb);

                const auto image = view.renderToImage((float) scale);

                if (!image.isValid())
                    return;

                const auto difference = differenceOf(
                    image, referenceLine(pointSize, penX, view.colour, scale));

                const auto allowed = rgb == 0 ? 0 : colourBlendRounding;

                check(difference.worst <= allowed,
                      Strings::format(
                          "{} points, colour {:06x}, pen {}: {} pixels differ, by "
                          "up to {}",
                          pointSize,
                          rgb,
                          penX,
                          difference.pixels,
                          difference.worst));
            }
};
} // namespace CoreGraphicsMatchTests
