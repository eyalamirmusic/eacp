#include <eacp/TestSupport/Pixels.h>
#include "Common.h"

// Drives View::renderToImage over a GPUView: the off-screen Frame renders the
// view's GPU content into an app-owned texture, GPUView reads it back, and the
// compositor folds it into the snapshot. Unlike the smoke tests -- which can
// only build resources because a real draw needs a frame + drawable -- these
// exercise an actual GPU render end to end and check the resulting pixels.
//
// Runs on both backends: Metal off-screen textures on Apple, D3D12 off-screen
// render targets on Windows, each self-skipping without a GPU device.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace
{
// Clears the whole view to a fixed colour and counts render() calls, so a test
// can prove a snapshot renders it exactly once (off-screen) rather than also
// presenting a live frame through paint().
struct ClearView final : GPUView
{
    explicit ClearView(const Graphics::Color& colorToUse)
        : clearColor(colorToUse)
    {
    }

    void render(Frame& frame) override
    {
        ++renders;
        auto pass = frame.beginPass({clearColor});
    }

    Graphics::Color clearColor;
    int renders = 0;
};

ShaderSource fillShaderSource()
{
    return nativeShaderSource("GPUSnapshot/fill");
}

// A premultiplied translucent red (rgb already scaled by alpha 0.5): the shape a
// normally alpha-blended fragment leaves in the target. Written verbatim under
// the default (no-blend) pipeline, so the read-back must un-premultiply it back
// to straight (0.5, 0, 0, 0.5) rather than leave it dark.
ShaderSource premulShaderSource()
{
    return nativeShaderSource("GPUSnapshot/premul");
}

// Draws a single oversized triangle covering the whole viewport with the given
// fragment shader, over the given clear colour.
struct TriangleView final : GPUView
{
    TriangleView(ShaderSource source, const Graphics::Color& clearToUse)
        : clearColor(clearToUse)
        , library(Device::shared().makeShaderLibrary(
              source.withVertex("vertexMain").withFragment("fragmentMain")))
        , vertexBuffer(Device::shared().makeBuffer(fullScreenTriangle))
        , pipeline(makePipeline())
    {
    }

    RenderPipeline makePipeline()
    {
        auto descriptor = RenderPipelineDescriptor {.library = &library,
                                                    .sampleCount = sampleCount()};
        descriptor.vertexLayout.attribute(VertexFormat::Float2, 0);
        descriptor.vertexLayout.stride = sizeof(float) * 2;

        return Device::shared().makeRenderPipeline(descriptor);
    }

    void render(Frame& frame) override
    {
        auto pass = frame.beginPass({clearColor});
        drawInto(pass);
    }

    void drawInto(RenderPass& pass)
    {
        pass.setPipeline(pipeline);
        pass.setVertexBuffer(vertexBuffer);
        pass.draw(3);
    }

    static constexpr float fullScreenTriangle[] = {-1.f, -1.f, 3.f, -1.f, -1.f, 3.f};

    Graphics::Color clearColor;
    ShaderLibrary library;
    Buffer vertexBuffer;
    RenderPipeline pipeline;
};

constexpr auto patternWidth = 41;
constexpr auto patternHeight = 27;
const auto greenCorner = Graphics::Rect {0.f, 0.f, 17.f, 9.f};
const auto translucentRedCorner = Graphics::Rect {26.f, 16.f, 15.f, 11.f};

struct PatternView final : GPUView
{
    PatternView()
    {
        setBounds({0.f, 0.f, float(patternWidth), float(patternHeight)});
    }

    void render(Frame& frame) override
    {
        auto pass = frame.beginPass({{0.f, 0.f, 1.f, 1.f}});
        pass.setScissorRect(greenCorner);
        green.drawInto(pass);
        pass.setScissorRect(translucentRedCorner);
        translucentRed.drawInto(pass);
    }

    TriangleView green {fillShaderSource(), {}};
    TriangleView translucentRed {premulShaderSource(), {}};
};

bool coversPixel(const Graphics::Rect& rect, int x, int y)
{
    return float(x) >= rect.x && float(x) < rect.x + rect.w && float(y) >= rect.y
           && float(y) < rect.y + rect.h;
}

bool isPatternPixel(const Graphics::Color& pixel, int x, int y)
{
    if (coversPixel(greenCorner, x, y))
        return isNearRgb8(pixel, 0, 255, 0, 2) && isOpaque(pixel);

    if (coversPixel(translucentRedCorner, x, y))
        return isNearRgb8(pixel, 128, 0, 0, 6) && byteDistance(pixel.a, 128) <= 6;

    return isNearRgb8(pixel, 0, 0, 255, 2) && isOpaque(pixel);
}

template <typename Matches>
bool everyPatternPixel(const Graphics::Image& image, const Matches& matches)
{
    if (image.width() != patternWidth || image.height() != patternHeight)
        return false;

    for (auto y = 0; y < patternHeight; ++y)
        for (auto x = 0; x < patternWidth; ++x)
            if (!matches(image.at(x, y), x, y))
                return false;

    return true;
}

Graphics::Image snapshotUnderTransparentChild(GPUView& view, float scale)
{
    auto child = Graphics::View {};
    child.setBounds({0.f, 0.f, 10.f, 10.f});
    view.addSubview(child);
    return view.renderToImage(scale);
}

#if EACP_HAS_CONTEXT
const auto paintedArea = Graphics::Rect {19.f, 4.f, 9.f, 6.f};

struct PaintedChild final : Graphics::View
{
    void paint(Graphics::Context& g) override
    {
        g.setColor({1.f, 0.f, 0.f});
        g.fillRect(getLocalBounds());
    }
};

struct PaintedNativeView final : Graphics::View
{
    PaintedNativeView() { setBounds(content.getLocalBounds()); }

    void paint(Graphics::Context& g) override
    {
        g.setColor({1.f, 0.f, 0.f});
        g.fillRect(paintedArea);
    }

    Graphics::Image renderNativeContent(float scale) override
    {
        return content.renderToImage(scale);
    }

    struct Content final : GPUView
    {
        Content()
        {
            setBounds({0.f, 0.f, float(patternWidth), float(patternHeight)});
        }

        void render(Frame& frame) override
        {
            auto pass = frame.beginPass({{0.f, 0.f, 0.5f, 0.5f}});
        }
    };

    Content content;
};
#endif
} // namespace

// The off-screen clear resolves and reads back as its exact colour, sized to the
// view's bounds at the requested scale.
auto tCapturesClearColor = test("GPUSnapshot/capturesClearColor") = []
{
    if (!Device::shared().isValid())
        return;

    auto view = ClearView {{0.f, 0.f, 1.f, 1.f}};
    view.setBounds({0.f, 0.f, 32.f, 24.f});

    auto image = view.renderToImage(2.f);

    check(image.isValid());
    check(image.width() == 64);
    check(image.height() == 48);
    check(isNearRgb8(image.at(32, 24), 0, 0, 255, 2)); // blue, everywhere
    check(isNearRgb8(image.at(1, 1), 0, 0, 255, 2));
};

// An actual pipeline draw runs through the off-screen frame: a full-viewport
// green triangle over a red clear reads back green.
auto tCapturesDrawnGeometry = test("GPUSnapshot/capturesDrawnGeometry") = []
{
    if (!Device::shared().isValid())
        return;

    auto view = TriangleView {fillShaderSource(), {1.f, 0.f, 0.f, 1.f}};
    check(view.pipeline.isValid());

    view.setBounds({0.f, 0.f, 40.f, 40.f});

    auto image = view.renderToImage(1.f);

    check(image.isValid());
    // green fill, not the red clear
    check(isNearRgb8(image.at(20, 20), 0, 255, 0, 2));
    check(isNearRgb8(image.at(3, 3), 0, 255, 0, 2));
};

// Translucent GPU content is composited premultiplied; the read-back
// un-premultiplies it so the Image holds straight alpha. A premultiplied
// (0.25, 0, 0, 0.5) target must come back as straight (128, 0, 0) at alpha 128,
// not the un-corrected (64, 0, 0).
auto tUnpremultipliesTranslucent =
    test("GPUSnapshot/unpremultipliesTranslucentContent") = []
{
    if (!Device::shared().isValid())
        return;

    auto view = TriangleView {premulShaderSource(), {0.f, 0.f, 0.f, 0.f}};
    check(view.pipeline.isValid());

    view.setBounds({0.f, 0.f, 40.f, 40.f});

    auto image = view.renderToImage(1.f);
    check(image.isValid());

    auto c = image.at(20, 20);
    check(isNearRgb8(c, 128, 0, 0, 6));
    check(byteDistance(c.a, 128) <= 6);
};

auto tPatternKeepsLayout =
    test("GPUSnapshot/everyPixelOfAPatternLandsWhereItWasDrawn") = []
{
    if (!Device::shared().isValid())
        return;

    auto view = PatternView {};
    check(everyPatternPixel(view.renderToImage(1.f), isPatternPixel));
};

auto tCompositedPatternMatchesPlain =
    test("GPUSnapshot/plainPatternMatchesTheCompositedOne") = []
{
    if (!Device::shared().isValid())
        return;

    auto view = PatternView {};
    auto plain = view.renderToImage(1.f);
    auto composited = snapshotUnderTransparentChild(view, 1.f);

    check(plain.isValid());
    check(composited.width() == plain.width());
    check(composited.height() == plain.height());
    check(plain.pixels() == composited.pixels());
};

#if EACP_HAS_CONTEXT
auto tChildIsComposited = test("GPUSnapshot/aVisibleChildIsDrawnOverTheContent") = []
{
    if (!Device::shared().isValid())
        return;

    auto view = PatternView {};
    auto child = PaintedChild {};
    child.setBounds(paintedArea);
    view.addSubview(child);

    auto matches = [](const Graphics::Color& pixel, int x, int y)
    {
        return coversPixel(paintedArea, x, y) ? isNearRgb8(pixel, 255, 0, 0, 2)
                                              : isPatternPixel(pixel, x, y);
    };

    check(everyPatternPixel(view.renderToImage(1.f), matches));
};

auto tLayerIsComposited =
    test("GPUSnapshot/aVisibleLayerShowsThroughTransparentContent") = []
{
    if (!Device::shared().isValid())
        return;

    auto view = ClearView {{0.f, 0.f, 0.f, 0.f}};
    view.setBounds({0.f, 0.f, float(patternWidth), float(patternHeight)});

    auto path = Graphics::Path {};
    path.addRect(paintedArea);
    auto layer = Graphics::ShapeLayer {};
    layer.setBounds(view.getLocalBounds());
    layer.setFillColor({1.f, 0.f, 0.f});
    layer.setPath(path);
    view.addLayer(layer);

    auto matches = [](const Graphics::Color& pixel, int x, int y)
    {
        return coversPixel(paintedArea, x, y)
                   ? isNearRgb8(pixel, 255, 0, 0, 2) && isOpaque(pixel)
                   : isClear(pixel);
    };

    check(everyPatternPixel(view.renderToImage(1.f), matches));
    view.removeLayer(layer);
};

auto tPaintIsComposited =
    test("GPUSnapshot/paintedContentShowsThroughTranslucentContent") = []
{
    if (!Device::shared().isValid())
        return;

    auto view = PaintedNativeView {};

    auto matches = [](const Graphics::Color& pixel, int x, int y)
    {
        return coversPixel(paintedArea, x, y)
                   ? isNearRgb8(pixel, 128, 0, 128, 6) && isOpaque(pixel)
                   : isNearRgb8(pixel, 0, 0, 255, 6)
                         && byteDistance(pixel.a, 128) <= 6;
    };

    check(everyPatternPixel(view.renderToImage(1.f), matches));
};
#endif

auto tCompositedMatchesPlain =
    test("GPUSnapshot/plainSnapshotMatchesTheCompositedOne") = []
{
    if (!Device::shared().isValid())
        return;

    for (auto alpha: {0.f, 0.02f, 0.3f, 0.5f, 0.77f, 1.f})
    {
        auto view = ClearView {{0.6f * alpha, 0.25f * alpha, alpha, alpha}};
        view.setBounds({0.f, 0.f, 40.f, 24.f});
        auto plain = view.renderToImage(2.f);
        auto composited = snapshotUnderTransparentChild(view, 2.f);

        check(plain.width() == 80 && plain.height() == 48);
        check(composited.width() == 80 && composited.height() == 48);
        check(plain.pixels() == composited.pixels());
    }
};

// A snapshot draws the GPU view once, off-screen: paint() must not also present
// a live frame. render() runs exactly once per renderToImage (via
// renderNativeContent), not a second time through paint()'s renderNow().
auto tSnapshotRendersOnce = test("GPUSnapshot/snapshotRendersOnce") = []
{
    if (!Device::shared().isValid())
        return;

    auto view = ClearView {{0.f, 0.f, 1.f, 1.f}};
    view.setBounds({0.f, 0.f, 16.f, 16.f});

    view.renders = 0; // discard any render from the resize above
    auto image = view.renderToImage(1.f);

    check(image.isValid());
    check(view.renders == 1);
};
