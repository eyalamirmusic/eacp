#include "Common.h"

#include <eacp/CanvasGPU/ComputeCanvas.h>
#include <eacp/TestSupport/Pixels.h>

#include <NanoTest/NanoTest.h>

#include <algorithm>
#include <cstdlib>

using namespace nano;
using namespace eacp;
using namespace eacp::UI;

namespace ColorCanvasComponentTests
{
namespace
{
constexpr auto hostSize = 160;

// In 8-bit steps: the host rounds once un-premultiplying a layer and once blending
// it.
constexpr auto compositeTolerance = 2;

struct CanvasComponent final : GPUComponent
{
    CanvasComponent(int width, int height, CanvasGPU::Backend backend)
        : canvas(width, height, backend)
    {
        setTransparent(true);
        setBounds({0.f, 0.f, (float) width, (float) height});
    }

    void render(GPU::Frame& frame) override { canvas.drawInto(frame); }

    CanvasGPU::ComputeColorCanvas canvas;
};

void drawScene(CanvasGPU::ComputeColorCanvas& canvas,
               double width,
               double height,
               Canvas::BlendMode mode)
{
    canvas.setBlendMode(Canvas::BlendMode::normal);
    canvas.setFillColor(0.9, 0.5, 0.1);
    canvas.fillRect({4, 5, width * 0.6, height * 0.5});

    auto disc = Canvas::Path {};
    disc.addEllipse({width * 0.2, height * 0.2, width * 0.5, height * 0.6});
    canvas.setBlendMode(mode);
    canvas.setFillColor(0.2, 0.4, 0.8);
    canvas.fill(disc);

    canvas.setBlendMode(Canvas::BlendMode::normal);
    canvas.setFillColor(0.1, 0.7, 0.3, 0.5);
    canvas.fillRect({width * 0.5, height * 0.4, width * 0.4, height * 0.5});
}

int overWhite(int premultiplied, int alpha)
{
    return premultiplied + 255 - alpha;
}

int largestDistanceOverWhite(const eacp::Graphics::Image& image,
                             int left,
                             int top,
                             const Canvas::ColorBitmap& bitmap)
{
    using Testing::byteDistance;
    auto largest = 0;

    for (auto y = 0; y < bitmap.height; ++y)
    {
        for (auto x = 0; x < bitmap.width; ++x)
        {
            auto shown = image.at(left + x, top + y);
            auto pixel = bitmap.at(x, y);
            largest = std::max({largest,
                                byteDistance(shown.r, overWhite(pixel.r, pixel.a)),
                                byteDistance(shown.g, overWhite(pixel.g, pixel.a)),
                                byteDistance(shown.b, overWhite(pixel.b, pixel.a))});
        }
    }

    return largest;
}

bool textureHoldsBitmap(const GPU::Texture& texture,
                        const Canvas::ColorBitmap& bitmap)
{
    if (texture.format() != GPU::TextureFormat::BGRA8Unorm
        || texture.width() != bitmap.width || texture.height() != bitmap.height)
        return false;

    auto bytes = Vector<std::uint8_t> {};
    bytes.resize(bitmap.width * bitmap.height * 4);
    texture.read(bytes.data());

    for (auto i = 0; i < bitmap.pixels.size(); ++i)
    {
        const auto& pixel = bitmap.pixels[i];

        if (bytes[4 * i] != pixel.b || bytes[4 * i + 1] != pixel.g
            || bytes[4 * i + 2] != pixel.r || bytes[4 * i + 3] != pixel.a)
            return false;
    }

    return true;
}

bool hasPartialAlpha(const Canvas::ColorBitmap& bitmap)
{
    auto isPartial = [](const Canvas::Rgba8& pixel)
    { return pixel.a > 100 && pixel.a < 155; };

    return std::any_of(bitmap.pixels.begin(), bitmap.pixels.end(), isPartial);
}

void checkShown(const eacp::Graphics::Image& image,
                const CanvasComponent& component,
                int left,
                int top)
{
    auto bitmap = component.canvas.getBitmap();

    check(hasPartialAlpha(bitmap));
    check(textureHoldsBitmap(component.getLayer().getTexture(), bitmap),
          "the component's texture holds the canvas's bytes");
    check(largestDistanceOverWhite(image, left, top, bitmap) <= compositeTolerance);
}

void checkCanvasesInATree(CanvasGPU::Backend backend)
{
    auto wide = CanvasComponent {97, 61, backend};
    auto tall = CanvasComponent {40, 73, backend};
    auto drawWide = [&](Canvas::BlendMode mode)
    { drawScene(wide.canvas, 97, 61, mode); };

    auto host = ComponentHost {};
    auto root = Component {};
    settle(host, root, (float) hostSize);
    root.addAndMakeVisible(wide);
    root.addAndMakeVisible(tall);
    wide.setBounds({7.f, 11.f, 97.f, 61.f});
    tall.setBounds({110.f, 80.f, 40.f, 73.f});

    drawWide(Canvas::BlendMode::luminosity);
    drawScene(tall.canvas, 40, 73, Canvas::BlendMode::overlay);

    auto first = host.renderToImage(1.f);
    checkShown(first, wide, 7, 11);
    checkShown(first, tall, 110, 80);

    auto unchanged = host.renderToImage(1.f);
    check(wide.getRenderCount() == 1, "nothing changed, nothing rendered");
    check(tall.getRenderCount() == 1);
    check(Testing::largestDifference(first, unchanged) == 0);

    drawWide(Canvas::BlendMode::difference);
    wide.repaint();
    auto redrawn = host.renderToImage(1.f);
    check(wide.getRenderCount() == 2);
    check(Testing::largestDifference(first, redrawn) > 0);
    checkShown(redrawn, wide, 7, 11);
    checkShown(redrawn, tall, 110, 80);
}
} // namespace

auto tDeviceCanvas = test("GPUComponent/ColorCanvas/showsACanvasDrawnOnTheGpu") = []
{
    if (hasDevice())
        checkCanvasesInATree(CanvasGPU::Backend::device);
};

auto tExecutorCanvas =
    test("GPUComponent/ColorCanvas/showsACanvasDrawnOnTheCpuExecutor") = []
{
    if (hasDevice())
        checkCanvasesInATree(CanvasGPU::Backend::executor);
};
} // namespace ColorCanvasComponentTests
