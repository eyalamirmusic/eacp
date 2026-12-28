#include "Common.h"

#include <NanoTest/NanoTest.h>

#include <eacp/TestSupport/Pixels.h>

#include <cmath>

using namespace eacp::Testing;

// A layer's contract with the component that owns it and the host that renders
// it, which is the part nothing on screen would report.
//
// It finds its way into a frame the way a PathShape does: by registering with
// its component in its constructor, so the host can walk the tree and fill every
// one of them before the frame's own pass opens. Miss that and the layer is
// simply never rendered -- there is no texture to draw, so the group it holds is
// absent and nothing says why.

using namespace nano;
using namespace eacp;
using namespace eacp::UI;

namespace LayerTests
{
auto tLayerRegisters = test("Layer/aLayerRegistersWithItsComponent") = []
{
    auto component = Component {};

    check(component.getLayers().size() == 0);

    {
        auto layer = Layer {component};

        check(component.getLayers().size() == 1);
        check(component.getLayers()[0] == &layer);
    }

    check(component.getLayers().size() == 0, "and is gone with it");
};

auto tLayerStartsEmpty = test("Layer/aLayerHasNothingInItUntilItIsRendered") = []
{
    auto component = Component {};
    auto layer = Layer {component};

    check(layer.isEmpty(), "so drawing it is a no-op rather than a black square");

    layer.setBounds({10.f, 20.f, 30.f, 40.f});

    check(sameRect(layer.getBounds(), {10.f, 20.f, 30.f, 40.f}));
    check(layer.isEmpty());
};

// The fade is applied where the layer is composited, so changing it is a repaint
// and not a re-render -- which is what makes an animated opacity affordable.
auto tOpacityDoesNotDirty = test("Layer/fadingALayerDoesNotRebuildIt") = []
{
    auto component = Component {};
    auto layer = Layer {component};

    layer.setOpacity(0.5f);

    check(layer.getOpacity() == 0.5f);

    layer.setOpacity(2.f);

    check(layer.getOpacity() == 1.f, "clamped, since it multiplies a colour");

    layer.setOpacity(-1.f);

    check(layer.getOpacity() == 0.f);
};

// Bounds it already has are not a change, because setting them asks for the
// content again and a layer re-rendered every frame for nothing is a render pass
// per frame for nothing.
auto tSameBoundsAreNotAChange = test("Layer/settingTheSameBoundsAsksForNothing") = []
{
    auto component = Component {};
    auto layer = Layer {component};

    layer.setBounds({0.f, 0.f, 50.f, 50.f});
    layer.setBounds({0.f, 0.f, 50.f, 50.f});

    check(sameRect(layer.getBounds(), {0.f, 0.f, 50.f, 50.f}));
};

// And the transform is the other one that is not: what the texture holds is the
// content as it was drawn, and the matrix places the quad it is composited as.
auto tTransformStartsAsIdentity = test("Layer/aLayerStartsUnturned") = []
{
    auto component = Component {};
    auto layer = Layer {component};

    check(layer.getTransform().isIdentity());

    layer.setTransform(GPUWidgets::AffineTransform::scaling(2.f, 2.f));

    check(layer.getTransform().a == 2.f);
    check(layer.getBounds().isEmpty(), "which the bounds know nothing about");
};

namespace
{
// A layer of one flat colour, so where it lands is the only thing a readback is
// reporting.
struct Square final : Component
{
    Square()
        : layer(*this)
    {
        layer.onPaint = [this](UI::Graphics& g)
        {
            g.setColour(Color::red());
            g.fillRect(layer.getBounds());
        };
    }

    void paint(UI::Graphics& g) override { g.drawLayer(layer); }

    Layer layer;
};

eacp::Graphics::Image renderSquare(const Rect& bounds,
                                   const GPUWidgets::AffineTransform& transform)
{
    auto content = Square {};
    content.layer.setBounds(bounds);
    content.layer.setTransform(transform);

    return renderAlone(content, 200.f, 200.f);
}

bool isRed(const eacp::Graphics::Image& image, int x, int y)
{
    auto pixel = image.at(x, y);
    return isOpaque(pixel) && pixel.r > 0.9f;
}

bool isEmpty(const eacp::Graphics::Image& image, int x, int y)
{
    return isClear(image.at(x, y));
}
} // namespace

auto tUnturnedLayerLandsInItsBounds =
    test("Layer/anUnturnedLayerFillsTheBoundsItWasGiven") = []
{
    if (!hasDevice())
        return;

    auto image = renderSquare({50.f, 50.f, 50.f, 50.f}, {});

    check(isRed(image, 75, 75), "inside");
    check(isEmpty(image, 120, 75), "and nothing past its right edge");
};

// A layer's drawing may render something else off-screen on the way - a
// picture made the first time it is drawn - which nests a frame and flushes
// the one rendering the layer. The drawing is recorded before the layer's
// pass opens, so that flush finds no encoder open.
auto tLayerDrawingRendersOffScreen =
    test("Layer/aLayerWhoseDrawingRendersOffScreenIsStillDrawn") = []
{
    if (!hasDevice())
        return;

    struct Nesting final : Component
    {
        Nesting()
            : layer(*this)
        {
            layer.onPaint = [this](UI::Graphics& g)
            {
                nested = renderSquare({0.f, 0.f, 10.f, 10.f}, {});
                g.setColour(Color::red());
                g.fillRect(layer.getBounds());
            };
        }

        void paint(UI::Graphics& g) override { g.drawLayer(layer); }

        Layer layer;
        eacp::Graphics::Image nested;
    };

    auto content = Nesting {};
    content.layer.setBounds({50.f, 50.f, 50.f, 50.f});

    auto image = renderAlone(content, 200.f, 200.f);

    check(isRed(content.nested, 5, 5), "the picture rendered inside");
    check(isRed(image, 75, 75), "and the layer around it");
};

// A tree recorded by hand before its first frame - paintDirtyComponents,
// which is what a headless snapshot and a test do - names a layer that has
// no texture yet. The recording has to name it all the same: the frame
// renders the layer and then plays the recording, and nothing would record
// the component again for the layer's sake.
auto tLayerRecordedBeforeItIsRendered =
    test("Layer/aLayerRecordedBeforeItsFirstFrameIsStillDrawn") = []
{
    if (!hasDevice())
        return;

    auto content = Square {};
    content.layer.setBounds({50.f, 50.f, 50.f, 50.f});

    auto host = ComponentHost {};

    host.setBackgroundColour(Color::transparent());
    host.setBounds({0.f, 0.f, 200.f, 200.f});
    host.resized();
    host.setRootComponent(content);

    // A first frame at the scale the rest is judged at, so a later one has
    // no reason of its own to record the tree again.
    check(isRed(host.renderToImage(1.f), 75, 75));

    // The layer moved, which empties it, and the tree recorded by hand
    // before the frame that fills it.
    content.layer.setBounds({100.f, 50.f, 50.f, 50.f});

    check(host.paintDirtyComponents() > 0, "recorded before the frame");
    check(content.layer.isEmpty(), "with the layer not yet rendered");
    check(!content.needsRepaint(), "and nothing left to record");

    auto image = host.renderToImage(1.f);

    check(isRed(image, 125, 75), "the layer is drawn all the same");
    check(isEmpty(image, 75, 75), "where it now is");
};

// The matrix is in the layer's own space, so this moves the content 60 to the
// right of wherever the bounds put it -- and a caller that wanted it moved
// would have set the bounds.
auto tTranslatedLayerMoves = test("Layer/aTranslatedLayerDrawsWhereItWasSent") = []
{
    if (!hasDevice())
        return;

    auto image = renderSquare({50.f, 50.f, 50.f, 50.f},
                              GPUWidgets::AffineTransform::translation(60.f, 0.f));

    check(isRed(image, 135, 75), "60 to the right");
    check(isEmpty(image, 75, 75), "and gone from where it was");
};

// About the layer's own top-left rather than the component's, which is the
// difference that lets a layer inside another one composite the same wherever
// the outer one put it.
auto tScaledLayerGrowsFromItsOwnOrigin =
    test("Layer/aScaledLayerGrowsFromItsOwnCorner") = []
{
    if (!hasDevice())
        return;

    auto image = renderSquare({50.f, 50.f, 50.f, 50.f},
                              GPUWidgets::AffineTransform::scaling(2.f, 2.f));

    check(isRed(image, 55, 55), "still anchored where the bounds are");
    check(isRed(image, 140, 140), "and twice as far across");
    check(isEmpty(image, 160, 160), "and no further");
};

auto tRotatedLayerTurns = test("Layer/aRotatedLayerIsCutByAnUprightScissor") = []
{
    if (!hasDevice())
        return;

    // A quarter turn about the middle of a 60-point square at (70, 70) leaves
    // it where it was, being square -- so what this reports is that a rotation
    // composites at all, and where a corner of it went.
    auto centred =
        GPUWidgets::AffineTransform::rotationAbout(3.14159265f / 4.f, {30.f, 30.f});

    auto image = renderSquare({70.f, 70.f, 60.f, 60.f}, centred);

    check(isRed(image, 100, 100), "the middle stays put");
    check(isRed(image, 100, 65), "and a corner comes round to the top");
    check(isEmpty(image, 75, 75), "leaving the old corner behind");
};

namespace
{
// A square inset from the layer's own corner on a fill of its bounds, so a
// layer rendered at the wrong size shows as the square moved and grown.
struct InsetSquare final : Component
{
    InsetSquare()
        : layer(*this)
    {
        layer.onPaint = [this](UI::Graphics& g)
        {
            auto bounds = layer.getBounds();

            g.setColour(Color::blue());
            g.fillRect(bounds);
            g.setColour(Color::red());
            g.fillRect({bounds.x + 10.f, bounds.y + 10.f, 20.f, 20.f});
        };
    }

    void paint(UI::Graphics& g) override { g.drawLayer(layer); }

    Layer layer;
};

struct LayerHost
{
    LayerHost()
    {
        host.setBounds({0.f, 0.f, 200.f, 200.f});
        host.resized();
    }

    eacp::Graphics::Image render(const Rect& bounds, float scale)
    {
        host.root.layer.setBounds(bounds);
        return host.renderToImage(scale);
    }

    HostFor<InsetSquare> host {HostOptions {.background = Color::transparent()}};
};

eacp::Graphics::Image renderFresh(const Rect& bounds, float scale)
{
    return LayerHost {}.render(bounds, scale);
}

bool samePixels(const eacp::Graphics::Image& a, const eacp::Graphics::Image& b)
{
    return a.width() == b.width() && a.height() == b.height()
           && largestDifference(a, b) <= 5;
}
} // namespace

// The texture is kept across a shrink, and the content has to land 1:1 in the
// corner of it that is composited -- not be stretched over the whole of it and
// then shown magnified.
auto tShrunkLayerMatchesAFreshOne =
    test("Layer/aShrunkLayerDrawsAsAFreshOneOfItsNewSize") = []
{
    if (!hasDevice())
        return;

    auto wide = Rect {20.f, 20.f, 150.f, 150.f};
    auto narrow = Rect {20.f, 20.f, 60.f, 60.f};

    auto layered = LayerHost {};

    check(samePixels(layered.render(wide, 1.f), renderFresh(wide, 1.f)));

    auto shrunk = layered.render(narrow, 1.f);

    check(isRed(shrunk, 35, 35), "the square where it was drawn");
    check(!isRed(shrunk, 60, 60), "at the size it was drawn");
    check(samePixels(shrunk, renderFresh(narrow, 1.f)), "pixel for pixel");

    check(samePixels(layered.render(wide, 1.f), renderFresh(wide, 1.f)),
          "and grown back again");
};

// Texels are device pixels, so content rendered for one scale is the wrong
// resolution at another and is rendered again rather than resampled.
auto tLayerFollowsTheScale = test("Layer/aLayerIsRenderedAgainAtANewScale") = []
{
    if (!hasDevice())
        return;

    auto wide = Rect {20.f, 20.f, 150.f, 150.f};
    auto narrow = Rect {20.f, 20.f, 60.f, 60.f};

    auto layered = LayerHost {};

    layered.render(wide, 1.f);

    check(samePixels(layered.render(wide, 2.f), renderFresh(wide, 2.f)));
    check(samePixels(layered.render(narrow, 1.f), renderFresh(narrow, 1.f)),
          "and kept the larger texture across the change");
};

namespace
{
struct Fill final : Component
{
    void paint(UI::Graphics& g) override
    {
        ++paints;
        g.setColour(colour);
        g.fillRect(getLocalBounds());
    }

    Color colour = red;
    int paints = 0;
};

// A child the layer captures, and a grandchild inside it, so a change deep in
// the subtree has somewhere to happen. The owner composites the layer only when
// asked, so a frame with it off shows what the frame itself drew.
struct Capturing final : Component
{
    Capturing()
        : layer(*this)
    {
        addAndMakeVisible(content);
        content.addAndMakeVisible(inner);

        layer.setContent(&content);
    }

    void resized() override
    {
        content.setBounds({20.f, 20.f, 40.f, 40.f});
        inner.setBounds({10.f, 10.f, 10.f, 10.f});
        layer.setBounds({10.f, 10.f, 60.f, 60.f});
    }

    void paint(UI::Graphics& g) override
    {
        if (composite)
            g.drawLayer(layer);
    }

    Fill content;
    Fill inner;
    Layer layer;
    bool composite = false;
};

struct CapturingHost
{
    CapturingHost()
    {
        host.setBounds({0.f, 0.f, 200.f, 200.f});
        host.resized();
    }

    eacp::Graphics::Image render() { return host.renderToImage(1.f); }

    HostFor<Capturing> host {HostOptions {.background = Color::transparent()}};
};

bool isColour(const eacp::Graphics::Image& image, int x, int y, const Color& c)
{
    return isOpaqueNear(image.at(x, y), c, 0.1f);
}
} // namespace

auto tContentIsCapturedNotDrawn =
    test("Layer/aCapturedSubtreeGoesIntoTheLayerAndNotTheFrame") = []
{
    if (!hasDevice())
        return;

    auto fixture = CapturingHost {};

    check(fixture.host.root.layer.getContent() == &fixture.host.root.content);

    auto uncomposited = fixture.render();

    check(isEmpty(uncomposited, 40, 40), "the frame steps over the subtree");
    check(!fixture.host.root.layer.isEmpty(), "and the layer holds it");
    check(fixture.host.getLastRenderedLayerCount() == 1);

    fixture.host.root.composite = true;
    fixture.host.root.repaint();

    auto composited = fixture.render();

    check(isColour(composited, 25, 25, red), "where the content sits");
    check(isEmpty(composited, 15, 15), "and not the rest of the bounds");
    check(isEmpty(composited, 65, 65), "nor past the content");

    // Moved by the composite rather than by the content, so what is drawn there
    // can only have come out of the texture.
    fixture.host.root.layer.setTransform(
        GPUWidgets::AffineTransform::translation(100.f, 0.f));

    auto moved = fixture.render();

    check(isColour(moved, 125, 25, red), "the texture, 100 to the right");
    check(isEmpty(moved, 25, 25), "and nothing left behind");
};

auto tCapturedChangeDirtiesTheLayer =
    test("Layer/aChangeInsideTheCapturedSubtreeRendersTheLayerAgain") = []
{
    if (!hasDevice())
        return;

    auto fixture = CapturingHost {};
    fixture.host.root.composite = true;

    fixture.render();
    fixture.render();

    check(fixture.host.getLastRenderedLayerCount() == 0, "nothing changed");

    fixture.host.root.inner.colour = green;
    fixture.host.root.inner.repaint();

    auto repainted = fixture.render();

    check(fixture.host.getLastRenderedLayerCount() == 1, "a repaint deep inside");
    check(isColour(repainted, 35, 35, green), "and the layer shows it");

    fixture.render();
    check(fixture.host.getLastRenderedLayerCount() == 0);

    // A move records nothing, and still changes what the layer holds.
    fixture.host.root.inner.setBounds({20.f, 20.f, 10.f, 10.f});

    auto moved = fixture.render();

    check(fixture.host.getLastRenderedLayerCount() == 1, "a move");
    check(isColour(moved, 45, 45, green));
    check(isColour(moved, 35, 35, red));

    fixture.host.root.inner.setVisible(false);

    auto hidden = fixture.render();

    check(fixture.host.getLastRenderedLayerCount() == 1, "a child hidden");
    check(isColour(hidden, 45, 45, red));
};

// A hidden child that was never painted goes on being owed a recording, and a
// layer judged by what is owed rather than by what was painted would be
// rendered every frame for as long as the child stays hidden.
auto tHiddenChildDoesNotKeepTheLayerBusy =
    test("Layer/aHiddenChildInsideTheCapturedSubtreeCostsNothing") = []
{
    if (!hasDevice())
        return;

    auto fixture = CapturingHost {};
    auto popup = Fill {};

    popup.setVisible(false);
    fixture.host.root.content.addChildComponent(popup);

    fixture.render();
    fixture.render();

    check(fixture.host.getLastRenderedLayerCount() == 0);
    check(fixture.host.getLastPaintedComponentCount() == 0);

    fixture.host.root.inner.repaint();
    fixture.render();

    check(fixture.host.getLastPaintedComponentCount() == 1,
          "painted for the layer, and counted");

    fixture.host.root.content.removeChildComponent(popup);
};

// Recorded by hand, as a headless snapshot does, before the frame that renders
// the layer: the recording is cleared without the layer having seen it, and
// the layer must still draw the new one.
auto tCapturedRecordedByHand =
    test("Layer/aCapturedSubtreeRecordedByHandIsStillRenderedAgain") = []
{
    if (!hasDevice())
        return;

    auto fixture = CapturingHost {};
    fixture.host.root.composite = true;

    fixture.render();

    fixture.host.root.inner.colour = green;
    fixture.host.root.inner.repaint();

    check(fixture.host.paintDirtyComponents() > 0);
    check(isColour(fixture.render(), 35, 35, green));
};

auto tClearingContentRestoresTheFrame =
    test("Layer/clearingTheContentPutsTheSubtreeBackInTheFrame") = []
{
    if (!hasDevice())
        return;

    auto fixture = CapturingHost {};

    check(isEmpty(fixture.render(), 25, 25));

    fixture.host.root.layer.setContent(nullptr);

    check(fixture.host.root.layer.getContent() == nullptr);
    check(isColour(fixture.render(), 25, 25, red), "drawn by the frame again");
};

auto tDeletedContentIsLetGo = test("Layer/aLayerLetsGoOfContentThatIsDeleted") = []
{
    auto owner = Component {};
    auto layer = Layer {owner};
    auto content = makeOwned<Component>();

    owner.addAndMakeVisible(*content);
    layer.setContent(content.get());

    check(layer.getContent() == content.get());

    content.reset();

    check(layer.getContent() == nullptr);
};

auto tRemovedContentIsLetGo = test("Layer/aLayerLetsGoOfContentThatIsRemoved") = []
{
    auto owner = Component {};
    auto content = Component {};
    auto layer = Layer {owner};

    owner.addAndMakeVisible(content);
    layer.setContent(&content);
    owner.removeChildComponent(content);

    check(layer.getContent() == nullptr);

    layer.setContent(&owner);

    check(layer.getContent() == nullptr, "and will not capture its own owner");
};

auto tDeletedContentRendersSafely =
    test("Layer/aFrameAfterTheContentIsDeletedDrawsNothingOfIt") = []
{
    if (!hasDevice())
        return;

    auto host = ComponentHost {};
    auto owner = Component {};
    auto layer = Layer {owner};
    auto content = makeOwned<Fill>();

    owner.addAndMakeVisible(*content);
    layer.setContent(content.get());
    layer.setBounds({0.f, 0.f, 50.f, 50.f});

    host.setBackgroundColour(Color::transparent());
    host.setBounds({0.f, 0.f, 100.f, 100.f});
    host.resized();
    host.setRootComponent(owner);
    content->setBounds({0.f, 0.f, 50.f, 50.f});

    check(isEmpty(host.renderToImage(1.f), 25, 25));

    content.reset();

    check(layer.getContent() == nullptr);
    check(isEmpty(host.renderToImage(1.f), 25, 25));
};

namespace
{
struct LayerQuadVertex
{
    float position[2];
};
} // namespace
} // namespace LayerTests

EACP_SHADER_VALUE(LayerTests::LayerQuadVertex, Float2)

namespace LayerTests
{
namespace
{
constexpr LayerQuadVertex fullLayerQuad[] = {
    {{-1.f, -1.f}},
    {{1.f, -1.f}},
    {{-1.f, 1.f}},
    {{1.f, -1.f}},
    {{1.f, 1.f}},
    {{-1.f, 1.f}},
};

struct DepthQuad final : GPU::ShaderProgram
{
    DepthQuad() { compile(); }

    void define() override
    {
        auto position = vertexInput(&LayerQuadVertex::position);

        setPosition(float4(position, depth, 1.f));
        setFragment(float4(color, 1.f));
    }

    GPU::Uniform<GPU::Float> depth;
    GPU::Uniform<GPU::Float3> color;

    EACP_SHADER(depth, color)
};

// Two quads covering the layer, the near one drawn first: only a depth test
// leaves it showing.
struct Scene final : Component
{
    Scene()
        : layer(*this)
    {
        layer.onRender = [this](GPU::RenderPass& pass, const Rect& area)
        {
            ++renders;
            lastArea = area;

            if (!prepared)
            {
                quads.setVertices(fullLayerQuad);
                quads.prepare(layer.getSampleCount(),
                              layer.hasDepth(),
                              GPU::PrimitiveTopology::Triangles,
                              GPU::BlendMode::None,
                              layer.getColorFormat());
                prepared = true;
            }

            quads.depth = 0.25f;
            quads.color = Array {1.f, 0.f, 0.f};
            pass.draw(quads);

            quads.depth = 0.75f;
            quads.color = Array {0.f, 1.f, 0.f};
            pass.draw(quads);
        };
    }

    void paint(UI::Graphics& g) override { g.drawLayer(layer); }

    Layer layer;
    DepthQuad quads;
    bool prepared = false;
    int renders = 0;
    Rect lastArea;
};

struct SceneHost
{
    SceneHost()
    {
        host.setBounds({0.f, 0.f, 100.f, 100.f});
        host.resized();
        host.root.layer.setBounds({20.f, 20.f, 50.f, 30.f});
    }

    HostFor<Scene> host {HostOptions {.background = Color::transparent()}};
};
} // namespace

auto tOwnPassIsCalledWithTheContentArea =
    test("Layer/anOnRenderLayerIsHandedItsAreaInDevicePixels") = []
{
    if (!hasDevice())
        return;

    auto fixture = SceneHost {};

    check(fixture.host.root.layer.getColorFormat() == GPU::PixelFormat::BGRA8Unorm);
    check(!fixture.host.root.layer.hasDepth());
    check(fixture.host.root.layer.getSampleCount() == 1);

    fixture.host.root.layer.setDepth(true);

    fixture.host.renderToImage(2.f);

    check(fixture.host.root.renders == 1);
    check(sameRect(fixture.host.root.lastArea, {0.f, 0.f, 100.f, 60.f}));
    check(fixture.host.root.layer.getTexture().hasDepth());

    fixture.host.renderToImage(2.f);

    check(fixture.host.root.renders == 1, "and not again while nothing changed");

    fixture.host.root.layer.setDirty();
    fixture.host.renderToImage(2.f);

    check(fixture.host.root.renders == 2, "until asked");
};

auto tOwnPassHasDepthAndComposites =
    test("Layer/anOnRenderLayerDepthTestsAndIsComposited") = []
{
    if (!hasDevice())
        return;

    auto fixture = SceneHost {};
    fixture.host.root.layer.setDepth(true);

    auto image = fixture.host.renderToImage(1.f);

    check(isColour(image, 45, 35, red), "the nearer quad, inside the bounds");
    check(isEmpty(image, 10, 10), "and nothing outside them");
    check(isEmpty(image, 80, 35));
};

auto tOwnPassMultisamples =
    test("Layer/aMultisampledOnRenderLayerIsResolvedAndComposited") = []
{
    if (!hasDevice() || !GPU::Device::shared().supportsSampleCount(4))
        return;

    auto fixture = SceneHost {};
    fixture.host.root.layer.setDepth(true);
    fixture.host.root.layer.setSampleCount(4);

    auto image = fixture.host.renderToImage(1.f);

    check(fixture.host.root.layer.getTexture().sampleCount() == 4);
    check(isColour(image, 45, 35, red));
};

namespace
{
// A captured child and an onRender layer after it, which is the arrangement
// that samples one layer from another: the second has to follow the first.
struct CapturedScene final : Component
{
    CapturedScene()
        : captured(*this)
        , projected(*this)
    {
        addAndMakeVisible(content);
        captured.setContent(&content);

        projected.onRender = [this](GPU::RenderPass&, const Rect&)
        {
            ++renders;
            sawCapturedReady = !captured.isEmpty();
        };
    }

    void resized() override
    {
        content.setBounds({0.f, 0.f, 40.f, 40.f});
        captured.setBounds({0.f, 0.f, 40.f, 40.f});
        projected.setBounds({0.f, 0.f, 40.f, 40.f});
    }

    Fill content;
    Layer captured;
    Layer projected;
    int renders = 0;
    bool sawCapturedReady = false;
};
} // namespace

auto tOwnPassFollowsAnEarlierLayer =
    test("Layer/anOnRenderLayerIsRenderedAgainWhenAnEarlierOneIs") = []
{
    if (!hasDevice())
        return;

    auto host = ComponentHost {};
    auto scene = CapturedScene {};

    host.setBounds({0.f, 0.f, 100.f, 100.f});
    host.resized();
    host.setRootComponent(scene);

    host.renderToImage(1.f);

    check(scene.renders == 1);
    check(scene.sawCapturedReady, "after the layer it samples");

    host.renderToImage(1.f);

    check(scene.renders == 1);

    scene.content.colour = green;
    scene.content.repaint();
    host.renderToImage(1.f);

    check(host.getLastRenderedLayerCount() == 2, "both of them");
    check(scene.renders == 2);
};

namespace
{
// A checkerboard of single device pixels, red and blue, on the screen's own
// pixel grid wherever the layer happens to sit. Drawn directly every pixel is
// one colour or the other; a layer that resamples its texture on the way to
// the screen -- stretched by its rounding, or placed between pixels -- bleeds
// neighbours together into purple.
struct Checkers final : Component
{
    Checkers()
        : layer(*this)
    {
        layer.onPaint = [this](UI::Graphics& g) { paintCheckers(g); };
    }

    void paint(UI::Graphics& g) override
    {
        if (throughLayer)
            g.drawLayer(layer);
        else
            paintCheckers(g);
    }

    // The pixels of the screen the layer's bounds cover entirely, as the
    // component's parent sits at the screen's origin.
    Rect coveredPixels() const
    {
        auto corner = getBounds();
        auto area = layer.getBounds();

        auto left = std::ceil((corner.x + area.x) * scale);
        auto top = std::ceil((corner.y + area.y) * scale);
        auto right = std::floor((corner.x + area.x + area.w) * scale);
        auto bottom = std::floor((corner.y + area.y + area.h) * scale);

        return {left, top, right - left, bottom - top};
    }

    void paintCheckers(UI::Graphics& g)
    {
        auto corner = getBounds();
        auto pixels = coveredPixels();

        for (auto y = (int) pixels.y; y < (int) pixels.bottom(); ++y)
        {
            for (auto x = (int) pixels.x; x < (int) pixels.right(); ++x)
            {
                g.setColour((x + y) % 2 == 0 ? red : blue);
                g.fillRect({(float) x / scale - corner.x,
                            (float) y / scale - corner.y,
                            1.f / scale,
                            1.f / scale});
            }
        }
    }

    Layer layer;
    float scale = 1.f;
    bool throughLayer = true;
};

struct CheckerRoot final : Component
{
    CheckerRoot() { addAndMakeVisible(checkers); }

    void resized() override { checkers.setBounds(where); }

    Rect where {5.45f, 3.15f, 100.f, 60.f};
    Checkers checkers;
};

struct CheckerHost
{
    CheckerHost(float scale, bool throughLayer)
    {
        host.root.checkers.scale = scale;
        host.root.checkers.throughLayer = throughLayer;
        host.root.checkers.layer.setBounds({10.3f, 7.7f, 33.3f, 20.6f});

        // Whole pixels at every scale tested, or the frame is stretched onto
        // the image and nothing in it is crisp.
        host.setBounds({0.f, 0.f, 80.f, 48.f});
        host.resized();
    }

    eacp::Graphics::Image render()
    {
        return host.renderToImage(host.root.checkers.scale);
    }

    void moveTo(Point corner)
    {
        host.root.where.x = corner.x;
        host.root.where.y = corner.y;
        host.root.resized();
    }

    HostFor<CheckerRoot> host {HostOptions {.background = Color::transparent()}};
};

int impurePixels(const eacp::Graphics::Image& image, const Rect& pixels)
{
    auto impure = 0;

    for (auto y = (int) pixels.y; y < (int) pixels.bottom(); ++y)
    {
        for (auto x = (int) pixels.x; x < (int) pixels.right(); ++x)
        {
            auto pixel = image.at(x, y);

            if (!isOpaqueNear(pixel, red, 0.02f)
                && !isOpaqueNear(pixel, blue, 0.02f))
                ++impure;
        }
    }

    return impure;
}

bool layerMatchesDirect(float scale, Point corner = {5.45f, 3.15f})
{
    auto layered = CheckerHost {scale, true};
    auto direct = CheckerHost {scale, false};

    layered.moveTo(corner);
    direct.moveTo(corner);

    auto throughLayer = layered.render();
    auto drawnDirectly = direct.render();
    auto pixels = layered.host.root.checkers.coveredPixels();

    auto impure = impurePixels(throughLayer, pixels);
    auto difference = largestDifference(throughLayer, drawnDirectly);

    check(impurePixels(drawnDirectly, pixels) == 0, "the reference is crisp");
    check(impure == 0,
          Strings::format("{} pixels resampled at scale {}", impure, scale));
    check(difference <= 4,
          Strings::format(
              "{} off what was drawn directly at scale {}", difference, scale));

    return impure == 0 && difference <= 4;
}
} // namespace

// Bounds a fraction of a pixel off the grid, in a component that is too, at
// scales that put them there in both directions. Rounded out to whole pixels,
// the texture used to be stretched over the bounds and filtered onto pixels it
// straddled; it is now placed texel to pixel, with the content drawn into it
// the fraction it is off, so it lands exactly where drawing it directly does.
auto tFractionalLayerIsTexelToPixel =
    test("Layer/aLayerOffThePixelGridCompositesTexelToPixel") = []
{
    if (!hasDevice())
        return;

    for (auto scale: {1.f, 1.25f, 1.5f, 2.f})
        layerMatchesDirect(scale);
};

// A move of the owner by less than a pixel changes which fraction the content
// has to be drawn at, so the layer is rendered again even though nothing in it
// changed -- and lands as one rendered fresh at its new place.
auto tSubPixelMoveRendersAgain =
    test("Layer/aLayerMovedByAFractionOfAPixelIsRenderedAgain") = []
{
    if (!hasDevice())
        return;

    auto fixture = CheckerHost {1.25f, true};

    fixture.render();
    fixture.render();

    check(fixture.host.getLastRenderedLayerCount() == 0, "settled");

    fixture.moveTo({5.75f, 3.5f});
    auto moved = fixture.render();

    check(fixture.host.getLastRenderedLayerCount() == 1);

    auto fresh = CheckerHost {1.25f, false};
    fresh.moveTo({5.75f, 3.5f});

    check(largestDifference(moved, fresh.render()) <= 4);
    check(impurePixels(moved, fixture.host.root.checkers.coveredPixels()) == 0);

    // A whole pixel is not a change of fraction: the texture still holds.
    fixture.moveTo({5.75f + 1.f / 1.25f, 3.5f});
    fixture.render();

    check(fixture.host.getLastRenderedLayerCount() == 0, "a whole pixel is free");

    check(layerMatchesDirect(1.25f, {5.75f + 1.f / 1.25f, 3.5f}));
};

// The phase the content was drawn at is undone where the transform is applied,
// so a turned layer still turns about its own corner off the grid. A quarter
// turn of a square about its middle covers the square again -- and turned about
// the texture's corner instead, it would be most of a pixel out along one axis
// or the other, into the pixels just past its edges.
auto tTurnedFractionalLayer =
    test("Layer/aLayerOffTheGridTurnsAboutItsOwnCorner") = []
{
    if (!hasDevice())
        return;

    auto square = Rect {50.3f, 50.6f, 60.f, 60.f};

    for (auto angle: {3.14159265f / 2.f, -3.14159265f / 2.f})
    {
        auto quarter =
            GPUWidgets::AffineTransform::rotationAbout(angle, {30.f, 30.f});
        auto turned = renderSquare(square, quarter);

        check(isRed(turned, 80, 80));
        check(isRed(turned, 53, 108) && isRed(turned, 107, 53), "corners stay put");

        check(isEmpty(turned, 49, 80) && isEmpty(turned, 80, 49),
              "nothing before the square's left and top edges");
        check(isEmpty(turned, 111, 80) && isEmpty(turned, 80, 111),
              "or past its right and bottom ones");
    }
};

// A scaled layer is filtered whatever phase it was drawn at, so it is drawn at
// none -- its texture's corner on the bounds' own -- and composited exactly
// there rather than snapped to a pixel. Scaled four times about that corner, a
// square off the grid covers 50.4 to 110.4 across and 50.6 to 110.6 down;
// snapped to the nearest pixel first, the corner would be 1.6 pixels out along
// each axis, across a whole pixel on every side.
auto tScaledLayerLandsExactly =
    test("Layer/aScaledLayerOffTheGridLandsWhereItsBoundsSay") = []
{
    if (!hasDevice())
        return;

    auto scaled = renderSquare({50.4f, 50.6f, 15.f, 15.f},
                               GPUWidgets::AffineTransform::scaling(4.f, 4.f));

    check(isEmpty(scaled, 49, 80) && isRed(scaled, 51, 80), "the left edge");
    check(isRed(scaled, 108, 80) && isEmpty(scaled, 111, 80), "the right one");
    check(isEmpty(scaled, 80, 49) && isRed(scaled, 80, 51), "the top edge");
    check(isRed(scaled, 80, 108) && isEmpty(scaled, 80, 111), "the bottom one");
};

namespace
{
// A path drawn as a mask, in a subtree a layer captures and stretches -- what
// a picture scaled to follow a resize does until it is built at its new size.
struct MaskContent final : Component
{
    MaskContent()
    {
        auto path = GPUWidgets::Path {};
        path.addRect({2.2f, 1.7f, 13.35f, 7.45f});

        shape.setBacking(PathShape::Backing::Mask);
        shape.setPath(path);
    }

    void paint(UI::Graphics& g) override
    {
        g.setColour(red);
        g.fillPath(shape);
    }

    PathShape shape {*this};
};

struct Stretched final : Component
{
    Stretched()
        : layer(*this)
    {
        addAndMakeVisible(content);
        layer.setContent(&content);
    }

    void resized() override
    {
        content.setBounds({3.3f, 2.6f, 20.f, 12.f});
        layer.setBounds({3.3f, 2.6f, 20.f, 12.f});
    }

    void paint(UI::Graphics& g) override { g.drawLayer(layer); }

    MaskContent content;
    Layer layer;
};

struct StretchedRoot final : Component
{
    StretchedRoot() { addAndMakeVisible(stretched); }

    void resized() override { stretched.setBounds(where); }

    Rect where {5.45f, 3.15f, 60.f, 40.f};
    Stretched stretched;
};

struct StretchedHost
{
    explicit StretchedHost(const GPUWidgets::AffineTransform& transform)
    {
        host.root.stretched.layer.setTransform(transform);
        host.setBounds({0.f, 0.f, 80.f, 48.f});
        host.resized();
    }

    eacp::Graphics::Image render() { return host.renderToImage(1.25f); }

    void moveTo(Point corner)
    {
        host.root.where.x = corner.x;
        host.root.where.y = corner.y;
        host.root.resized();
    }

    HostFor<StretchedRoot> host {HostOptions {.background = Color::transparent()}};
};
} // namespace

// A move by a fraction of a pixel is a new phase only to a layer composited
// texel to pixel. A scaled or turned one is filtered wherever it lands, so its
// texture holds -- the masks of the content it captures included, which are
// rasterized for where they land in the texture rather than on the screen --
// and it lands as one rendered fresh at the new place does.
auto tTransformedLayerKeepsItsTexture =
    test("Layer/aTransformedLayerMovedByAFractionOfAPixelIsNotRenderedAgain") = []
{
    if (!hasDevice())
        return;

    using Transform = GPUWidgets::AffineTransform;

    for (auto transform:
         {Transform::scaling(1.5f, 1.5f), Transform::rotationAbout(0.3f, {10.f, 6.f})})
    {
        auto fixture = StretchedHost {transform};

        fixture.render();
        fixture.render();

        check(fixture.host.getLastRenderedLayerCount() == 0, "settled");

        fixture.moveTo({5.75f, 3.5f});
        auto moved = fixture.render();

        check(fixture.host.getLastRenderedLayerCount() == 0, "a fraction is free");

        auto fresh = StretchedHost {transform};
        fresh.moveTo({5.75f, 3.5f});

        check(largestDifference(moved, fresh.render()) <= 4);
    }

    // Untransformed, the same move is a new phase and costs a pass.
    auto fixture = StretchedHost {Transform {}};

    fixture.render();
    fixture.render();
    fixture.moveTo({5.75f, 3.5f});
    fixture.render();

    check(fixture.host.getLastRenderedLayerCount() == 1, "untransformed it is not");
};

namespace
{
using Transform = GPUWidgets::AffineTransform;

struct Scrolled final : Component
{
    Scrolled()
    {
        addAndMakeVisible(square);
        square.setPaintingIsUnclipped(true);
        square.layer.setBounds({0.f, 0.f, 20.f, 20.f});
    }

    void resized() override { square.setBounds({10.f, 10.f, 20.f, 20.f}); }

    Square square;
};

struct ScrolledHost
{
    ScrolledHost()
    {
        host.setBounds({0.f, 0.f, 200.f, 200.f});
        host.resized();
        host.paintDirtyComponents();
    }

    void scrollTo(float y)
    {
        host.root.square.setBounds({10.f, 10.f - y, 20.f, 20.f});
    }

    bool fadingAsks(float opacity)
    {
        auto before = host.getFrameRequestCount();
        host.root.square.layer.setOpacity(opacity);
        return host.getFrameRequestCount() != before;
    }

    bool placingAsks(const Transform& transform)
    {
        auto before = host.getFrameRequestCount();
        host.root.square.layer.setTransform(transform);
        return host.getFrameRequestCount() != before;
    }

    bool movingAsks(float x, float y)
    {
        return placingAsks(Transform::translation(x, y));
    }

    HostFor<Scrolled> host {HostOptions {.background = Color::transparent()}};
};
} // namespace

auto tOffScreenLayerAsksForNoFrame =
    test("Layer/aChangeToALayerOutOfViewAsksForNoFrame") = []
{
    auto fixture = ScrolledHost {};

    check(fixture.fadingAsks(0.5f), "in view");
    check(fixture.movingAsks(5.f, 5.f));

    for (auto y: {4000.f, -4000.f})
    {
        fixture.scrollTo(y);

        check(!fixture.fadingAsks(0.25f), "out of view");
        check(!fixture.movingAsks(3.f, 3.f));
    }
};

auto tLayerCrossingTheEdgeAsksForAFrame =
    test("Layer/aTransformThatCrossesTheEdgeOfTheHostAsksForAFrame") = []
{
    auto fixture = ScrolledHost {};

    check(fixture.movingAsks(1000.f, 0.f), "out of view");
    check(!fixture.movingAsks(1100.f, 0.f), "further out");
    check(fixture.movingAsks(0.f, 0.f), "and back in");

    fixture.scrollTo(4000.f);

    check(fixture.movingAsks(0.f, 4000.f), "in by its transform");
    check(fixture.fadingAsks(0.5f), "and in view there");

    check(fixture.placingAsks(Transform::scaling(500.f, 500.f)));
    check(fixture.fadingAsks(0.25f), "large enough to reach the host");
};

auto tRevealedLayerShowsItsValues =
    test("Layer/aLayerBroughtBackShowsWhatChangedWhileItWasOut") = []
{
    if (!hasDevice())
        return;

    auto fixture = ScrolledHost {};
    fixture.host.renderToImage(1.f);

    fixture.scrollTo(4000.f);
    fixture.host.renderToImage(1.f);

    check(!fixture.movingAsks(50.f, 0.f));

    auto before = fixture.host.getFrameRequestCount();
    fixture.scrollTo(0.f);
    check(fixture.host.getFrameRequestCount() != before, "a scroll asks");

    auto moved = fixture.host.renderToImage(1.f);

    check(isRed(moved, 70, 20), "at its current transform");
    check(isEmpty(moved, 20, 20));

    fixture.scrollTo(4000.f);
    fixture.host.renderToImage(1.f);

    check(!fixture.fadingAsks(0.f));

    fixture.scrollTo(0.f);

    check(isEmpty(fixture.host.renderToImage(1.f), 70, 20), "at its opacity");
};

auto tGrownHostRevealsALayer =
    test("Layer/aHostGrownToRevealALayerShowsItsCurrentTransform") = []
{
    if (!hasDevice())
        return;

    auto fixture = ScrolledHost {};
    check(fixture.movingAsks(0.f, 300.f), "out of view");
    fixture.host.renderToImage(1.f);

    check(!fixture.movingAsks(100.f, 300.f));

    auto before = fixture.host.getFrameRequestCount();
    fixture.host.setBounds({0.f, 0.f, 200.f, 400.f});
    fixture.host.resized();

    check(fixture.host.getFrameRequestCount() != before);
    check(fixture.fadingAsks(1.f), "in view of the larger host");
    check(isRed(fixture.host.renderToImage(1.f), 120, 320));
};

namespace
{
struct CapturedLayer final : Component
{
    CapturedLayer()
        : capture(*this)
    {
        addAndMakeVisible(square);
        square.layer.setBounds({0.f, 0.f, 20.f, 20.f});
        capture.setContent(&square);
    }

    void resized() override
    {
        square.setBounds({10.f, 10.f, 20.f, 20.f});
        capture.setBounds({0.f, 0.f, 60.f, 60.f});
    }

    void paint(UI::Graphics& g) override { g.drawLayer(capture); }

    Square square;
    Layer capture;
};

struct CapturedLayerHost
{
    CapturedLayerHost()
    {
        host.setBounds({0.f, 0.f, 200.f, 200.f});
        host.resized();
        host.paintDirtyComponents();
    }

    bool fadingAsksForAFrame(float opacity)
    {
        auto before = host.getFrameRequestCount();
        host.root.square.layer.setOpacity(opacity);
        return host.getFrameRequestCount() != before;
    }

    HostFor<CapturedLayer> host {HostOptions {.background = Color::transparent()}};
};
} // namespace

auto tCapturedLayerJudgedByItsCapture =
    test("Layer/aCapturedLayerIsJudgedByWhereTheCaptureLands") = []
{
    auto fixture = CapturedLayerHost {};
    auto& root = fixture.host.root;

    check(fixture.fadingAsksForAFrame(0.5f));

    root.capture.setTransform(Transform::translation(1000.f, 0.f));
    check(!fixture.fadingAsksForAFrame(0.6f), "carried out of view");

    root.square.setBounds({1000.f, 10.f, 20.f, 20.f});
    root.capture.setBounds({1000.f, 0.f, 60.f, 60.f});
    fixture.host.paintDirtyComponents();
    root.capture.setTransform(Transform::translation(-1000.f, 0.f));
    check(fixture.fadingAsksForAFrame(0.7f), "carried into view");
};

auto tHiddenCaptureIsStale =
    test("Layer/aLayerFadedInsideACaptureOutOfViewStillRendersTheCaptureAgain") = []
{
    if (!hasDevice())
        return;

    auto fixture = CapturedLayerHost {};
    auto& root = fixture.host.root;

    root.capture.setTransform(Transform::translation(1000.f, 0.f));
    fixture.host.renderToImage(1.f);
    fixture.host.renderToImage(1.f);

    check(fixture.host.getLastRenderedLayerCount() == 0, "settled");
    check(!fixture.fadingAsksForAFrame(0.f));

    root.capture.setTransform({});
    auto revealed = fixture.host.renderToImage(1.f);

    check(fixture.host.getLastRenderedLayerCount() == 1);
    check(isEmpty(revealed, 20, 20), "faded out in the capture too");
};

namespace
{
struct TranslatedPaint final : Component
{
    TranslatedPaint()
        : layer(*this)
    {
        layer.setBounds({0.f, 0.f, 20.f, 20.f});
    }

    void paint(UI::Graphics& g) override
    {
        g.translate(0.f, -4000.f);
        g.drawLayer(layer);
    }

    Layer layer;
};

struct Borrower final : Component
{
    void paint(UI::Graphics& g) override { g.drawLayer(lender.layer); }

    Square lender;
};
} // namespace

auto tLayerJudgedByWhereItIsDrawn =
    test("Layer/aLayerIsJudgedByWhereItsOwnerDrewIt") = []
{
    auto host = ComponentHost {};
    auto root = TranslatedPaint {};

    settle(host, root, 200.f);
    root.layer.setBounds({0.f, 4000.f, 20.f, 20.f});
    host.paintDirtyComponents();

    auto before = host.getFrameRequestCount();
    root.layer.setOpacity(0.5f);
    check(host.getFrameRequestCount() != before, "translated into view");

    root.layer.setBounds({0.f, 0.f, 20.f, 20.f});
    host.paintDirtyComponents();

    before = host.getFrameRequestCount();
    root.layer.setOpacity(0.25f);
    check(host.getFrameRequestCount() == before, "translated out of view");
};

auto tBorrowedLayerAlwaysAsks =
    test("Layer/aLayerDrawnByAnotherComponentAlwaysAsksForAFrame") = []
{
    auto host = ComponentHost {};
    auto root = Borrower {};

    settle(host, root, 200.f);
    root.lender.layer.setBounds({0.f, 0.f, 20.f, 20.f});
    root.addAndMakeVisible(root.lender);
    root.lender.setBounds({4000.f, 0.f, 20.f, 20.f});
    host.paintDirtyComponents();

    auto before = host.getFrameRequestCount();
    root.lender.layer.setOpacity(0.5f);
    check(host.getFrameRequestCount() != before);
};
} // namespace LayerTests
