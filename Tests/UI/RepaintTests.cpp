#include "Common.h"

#include <NanoTest/NanoTest.h>

// Which components a change actually repaints.
//
// The tier's claim is that paint() runs where repaint() was called and nowhere
// else -- so an animation costs the paint of the one component that is animating
// however large the tree around it is. What makes that true is two bits per
// component and one invariant: a component with either bit set has every one of
// its ancestors marked, or the walk that skips clean subtrees would step over it.
//
// The interesting cases are the ones where the answer is *no* repaint: a move, a
// reorder, a visibility change. Each of those changes the picture without
// changing any recording in it, and paying a paint for one is the thing this
// whole arrangement exists to stop.

using namespace nano;
using namespace eacp;
using namespace eacp::UI;

namespace
{
struct Counter final : Component
{
    void paint(UI::Graphics&) override { ++paints; }

    int paints = 0;
};

// A host with a root and two children, painted once so that everything in it is
// settled -- which is the state every question below is asked from.
struct Tree
{
    Tree()
    {
        host.setRootComponent(root);
        root.setBounds({0.f, 0.f, 200.f, 100.f});

        root.addAndMakeVisible(first);
        root.addAndMakeVisible(second);

        first.setBounds({0.f, 0.f, 50.f, 50.f});
        second.setBounds({50.f, 0.f, 50.f, 50.f});

        host.paintDirtyComponents();
    }

    ComponentHost host;
    Counter root;
    Counter first;
    Counter second;
};
} // namespace

auto tEverythingStartsStale =
    test("Repaint/aComponentThatHasNeverPaintedOwesOne") = []
{
    auto component = Component {};

    check(component.needsRepaint());
};

auto tSettledTreePaintsNothing = test("Repaint/aSettledTreePaintsNothing") = []
{
    if (!hasDevice())
        return;

    auto tree = Tree {};

    check(tree.root.paints == 1, "everything was painted once on the way in");
    check(tree.first.paints == 1);

    check(tree.host.paintDirtyComponents() == 0, "and nothing after that");
    check(tree.root.paints == 1);
};

auto tOnlyTheOneThatAsked = test("Repaint/onlyTheComponentThatAskedIsPainted") = []
{
    if (!hasDevice())
        return;

    auto tree = Tree {};

    tree.first.repaint();

    check(tree.host.paintDirtyComponents() == 1);

    check(tree.first.paints == 2);
    check(tree.second.paints == 1, "its sibling is not asked");
    check(tree.root.paints == 1, "and neither is the parent holding it");
};

auto tAncestorsAreMarked = test("Repaint/aRepaintDeepInATreeIsReachedByTheWalk") = []
{
    if (!hasDevice())
        return;

    auto tree = Tree {};

    auto deep = Counter {};
    tree.first.addAndMakeVisible(deep);
    deep.setBounds({0.f, 0.f, 10.f, 10.f});

    // Added to a tree that had settled: nothing above it knew there was anything
    // left to do, and the walk only descends where there is.
    check(tree.host.paintDirtyComponents() == 1);
    check(deep.paints == 1);

    deep.repaint();

    check(tree.host.paintDirtyComponents() == 1);
    check(deep.paints == 2);
};

auto tMovingIsNotRepainting = test("Repaint/movingAComponentDoesNotRepaintIt") = []
{
    if (!hasDevice())
        return;

    auto tree = Tree {};

    tree.first.setBounds({20.f, 20.f, 50.f, 50.f});

    check(!tree.first.needsRepaint(), "the recording is in its own space");
    check(tree.host.paintDirtyComponents() == 0);
    check(tree.first.paints == 1);
};

auto tResizingIsRepainting = test("Repaint/resizingAComponentRepaintsIt") = []
{
    if (!hasDevice())
        return;

    auto tree = Tree {};

    tree.first.setBounds({0.f, 0.f, 80.f, 50.f});

    check(tree.first.needsRepaint(), "a paint() draws in local bounds");
    check(tree.host.paintDirtyComponents() == 1);
    check(tree.first.paints == 2);
};

auto tReorderingIsNotRepainting =
    test("Repaint/reorderingSiblingsRepaintsNeither") = []
{
    if (!hasDevice())
        return;

    auto tree = Tree {};

    tree.first.toFront();

    check(tree.host.paintDirtyComponents() == 0, "order is read as the frame draws");
    check(tree.first.paints == 1);
    check(tree.second.paints == 1);
};

auto tHidingIsNotRepainting = test("Repaint/hidingAndShowingRepaintsNothing") = []
{
    if (!hasDevice())
        return;

    auto tree = Tree {};

    tree.first.setVisible(false);
    check(tree.host.paintDirtyComponents() == 0);

    tree.first.setVisible(true);
    check(tree.host.paintDirtyComponents() == 0,
          "it replays what it was hidden with");
    check(tree.first.paints == 1);
};

auto tHiddenBeforeItEverPainted =
    test("Repaint/aComponentHiddenBeforeItEverPaintedIsPaintedWhenItIsShown") = []
{
    if (!hasDevice())
        return;

    auto tree = Tree {};

    auto late = Counter {};
    late.setVisible(false);
    tree.root.addChildComponent(late);
    late.setBounds({0.f, 0.f, 10.f, 10.f});

    check(tree.host.paintDirtyComponents() == 0,
          "a hidden component is not painted");
    check(late.paints == 0);

    late.setVisible(true);

    // The walk steps over hidden subtrees, so what one of them is owed has to be
    // carried up rather than forgotten -- otherwise nothing would ever reach it.
    check(tree.host.paintDirtyComponents() == 1);
    check(late.paints == 1);
};

auto tRepaintDuringPaint =
    test("Repaint/aRepaintFromInsideAPaintIsAnsweredByTheNextOne") = []
{
    if (!hasDevice())
        return;

    struct Restless final : Component
    {
        void paint(UI::Graphics&) override
        {
            ++paints;

            if (paints < 3)
                repaint();
        }

        int paints = 0;
    };

    auto host = ComponentHost {};
    auto restless = Restless {};

    host.setRootComponent(restless);
    restless.setBounds({0.f, 0.f, 50.f, 50.f});

    check(host.paintDirtyComponents() == 1);
    check(restless.paints == 1, "the request is for the next frame, not this one");

    check(host.paintDirtyComponents() == 1);
    check(restless.paints == 2);

    check(host.paintDirtyComponents() == 1);
    check(restless.paints == 3);

    check(host.paintDirtyComponents() == 0, "and it settles when it stops asking");
};

namespace
{
struct Shaped final : Component
{
    Shaped()
        : shape(*this)
    {
    }

    void paint(UI::Graphics& g) override
    {
        ++paints;
        g.fillPath(shape);
    }

    PathShape shape;
    int paints = 0;
};

// A shape on a settled host, which is the state every question below is asked
// from: whatever the call did, it did it to something that owed no paint.
struct ShapedTree
{
    ShapedTree()
    {
        host.setRootComponent(shaped);
        shaped.setBounds({0.f, 0.f, 50.f, 50.f});
        host.paintDirtyComponents();
    }

    ComponentHost host;
    Shaped shaped;
};
} // namespace

auto tPathShapeRepaints =
    test("Repaint/settingAPathRepaintsTheComponentThatDrawsIt") = []
{
    if (!hasDevice())
        return;

    auto tree = ShapedTree {};

    tree.shaped.shape.setPath(rect({0.f, 0.f, 10.f, 10.f}));

    // The recorded quad carries the shape's bounds and its rect of the atlas,
    // and both are about to be different -- so the component that drew it has to
    // be asked again, and nothing but the shape itself knows that.
    check(tree.shaped.needsRepaint());
    check(tree.host.paintDirtyComponents() == 1);
};

// The rung-3 claim, and the reason a layout may rebuild every path it owns
// without first working out whether it had to: a shape set to the geometry it
// already holds is not a shape that changed.
auto tSamePathIsNotAChange =
    test("Repaint/settingTheGeometryAShapeAlreadyHoldsDoesNothing") = []
{
    if (!hasDevice())
        return;

    auto tree = ShapedTree {};

    tree.shaped.shape.setPath(rect({0.f, 0.f, 10.f, 10.f}));
    tree.host.paintDirtyComponents();

    check(!tree.shaped.needsRepaint(), "settled");

    // Built again from scratch rather than the same object handed back, which
    // is what a resized() does: the same arithmetic over the same inputs, so
    // the same bits.
    tree.shaped.shape.setPath(rect({0.f, 0.f, 10.f, 10.f}));

    check(!tree.shaped.needsRepaint(), "the same shape is not a new shape");
    check(tree.host.paintDirtyComponents() == 0);
};

auto tDifferentPathIsAChange = test("Repaint/aShapeThatMovedOrGrewIsAChange") = []
{
    if (!hasDevice())
        return;

    auto tree = ShapedTree {};

    tree.shaped.shape.setPath(rect({0.f, 0.f, 10.f, 10.f}));
    tree.host.paintDirtyComponents();

    tree.shaped.shape.setPath(rect({0.f, 0.f, 10.f, 10.5f}));

    check(tree.shaped.needsRepaint(), "half a point is still a different shape");
    check(tree.host.paintDirtyComponents() == 1);
};

// The rule is not part of the geometry, but it decides what the geometry means,
// so it is part of the key.
auto tFillRuleIsPartOfTheKey =
    test("Repaint/theSamePointsUnderADifferentRuleAreADifferentShape") = []
{
    if (!hasDevice())
        return;

    auto tree = ShapedTree {};

    auto ring = rect({0.f, 0.f, 10.f, 10.f});
    ring.addRect({2.f, 2.f, 6.f, 6.f});

    tree.shaped.shape.setPath(ring, GPUWidgets::FillRule::NonZero);
    tree.host.paintDirtyComponents();

    tree.shaped.shape.setPath(ring, GPUWidgets::FillRule::EvenOdd);

    check(tree.shaped.needsRepaint(), "one of these has a hole in it");
    check(tree.host.paintDirtyComponents() == 1);
};

// Clearing drops the geometry rather than remembering it, so the shape that was
// there is not mistaken for the shape that is coming back.
auto tClearedThenSetAgainRepaints =
    test("Repaint/aClearedShapeGivenItsOldPathBackIsAChange") = []
{
    if (!hasDevice())
        return;

    auto tree = ShapedTree {};

    tree.shaped.shape.setPath(rect({0.f, 0.f, 10.f, 10.f}));
    tree.host.paintDirtyComponents();

    tree.shaped.shape.clear();
    tree.host.paintDirtyComponents();

    tree.shaped.shape.setPath(rect({0.f, 0.f, 10.f, 10.f}));

    check(tree.shaped.needsRepaint());
    check(tree.host.paintDirtyComponents() == 1);
};

// A child rather than the root, because the root's own bit is read directly
// and a child's is only reached through the chain above it -- which is what the
// walk recomputes on the way out, and what it once forgot to count a component
// marked by its own paint() in.
auto tChildRepaintDuringPaint =
    test("Repaint/aRepaintFromInsideAChildsPaintIsAnsweredByTheNextOne") = []
{
    if (!hasDevice())
        return;

    struct Restless final : Component
    {
        void paint(UI::Graphics&) override
        {
            ++paints;

            if (paints < 2)
                repaint();
        }

        int paints = 0;
    };

    auto tree = Tree {};
    auto restless = Restless {};

    tree.root.addAndMakeVisible(restless);
    restless.setBounds({100.f, 0.f, 50.f, 50.f});

    check(tree.host.paintDirtyComponents() == 1);
    check(restless.paints == 1);

    check(tree.host.paintDirtyComponents() == 1,
          "the chain above it still leads here");
    check(restless.paints == 2);

    check(tree.host.paintDirtyComponents() == 0);
};

namespace
{
// A component that builds its shape where the drawing happens rather than ahead
// of it: the path is whatever the width says, worked out inside paint().
struct PaintTimeShape final : Component
{
    PaintTimeShape()
        : shape(*this)
    {
    }

    void setWidth(float newWidth)
    {
        width = newWidth;
        repaint();
    }

    void paint(UI::Graphics& g) override
    {
        ++paints;

        shape.setPath(rect({0.f, 0.f, width, 10.f}));

        g.setColour(red);
        g.fillPath(shape);
    }

    PathShape shape;
    float width = 10.f;
    int paints = 0;
};

struct PaintTimeTree
{
    PaintTimeTree()
    {
        host.setBackgroundColour(Color::white());
        host.setBounds({0.f, 0.f, 64.f, 64.f});
        host.resized();
        host.setRootComponent(root);
        root.setBounds({0.f, 0.f, 64.f, 64.f});

        root.addAndMakeVisible(shaped);
        shaped.setBounds({10.f, 10.f, 40.f, 20.f});
    }

    ComponentHost host;
    Counter root;
    PaintTimeShape shaped;
};

bool isRed(const eacp::Graphics::Image& image, int x, int y)
{
    auto pixel = image.at(x, y);
    return pixel.r > 0.9f && pixel.g < 0.1f && pixel.b < 0.1f;
}
} // namespace

// The frame that paints the component is the frame that draws its shape: the
// mask is rasterized once the walk has said what it is, before the pass that
// samples it opens.
auto tPathSetInPaint =
    test("Repaint/aPathSetInsidePaintIsDrawnOnTheFrameThatSetIt") = []
{
    if (!hasDevice())
        return;

    auto tree = PaintTimeTree {};

    auto image = tree.host.renderToImage(1.f);

    check(!tree.shaped.shape.isEmpty(), "rasterized on the first frame");
    check(isRed(image, 15, 15), "and drawn on it");
    check(!isRed(image, 30, 15), "only as far as the path reaches");
};

auto tPathChangedInPaint =
    test("Repaint/aPathChangedInsidePaintIsDrawnOnTheFrameThatChangedIt") = []
{
    if (!hasDevice())
        return;

    auto tree = PaintTimeTree {};

    (void) tree.host.renderToImage(1.f);

    tree.shaped.setWidth(30.f);

    auto image = tree.host.renderToImage(1.f);

    check(isRed(image, 15, 15));
    check(isRed(image, 35, 15), "the new geometry rather than the last frame's");
};

// Bringing the shape into the frame that set it is the whole of the answer: no
// paint is left owing, so nothing asks for a frame after it.
auto tPathSetInPaintSettles =
    test("Repaint/aPathSetInsidePaintLeavesNothingForTheNextFrame") = []
{
    if (!hasDevice())
        return;

    auto tree = PaintTimeTree {};

    (void) tree.host.renderToImage(1.f);

    check(!tree.shaped.needsRepaint());
    check(!tree.root.needsRepaint());

    auto paints = tree.shaped.paints;
    (void) tree.host.renderToImage(1.f);

    check(tree.shaped.paints == paints, "the next frame paints nothing");
};

namespace
{
// A host with nothing painted yet, white, for the trees below to be put in.
void settle(ComponentHost& host, Component& root, float size)
{
    host.setBackgroundColour(Color::white());
    host.setBounds({0.f, 0.f, size, size});
    host.resized();
    host.setRootComponent(root);
    root.setBounds({0.f, 0.f, size, size});
}
} // namespace

// The pass after the walk may not move the atlas, every uv the walk recorded
// being in it as it is. A shape that needs a larger one waits for the next
// frame's pass, which may grow it -- and is not reported as dropped meanwhile,
// since it is not missing for want of room the atlas could not find.
auto tPathSetInPaintDeferredByAFullAtlas =
    test("Repaint/aPathSetInPaintThatOutgrowsTheAtlasWaitsAFrame") = []
{
    if (!hasDevice())
        return;

    // A mask a hundred pixels square, which the atlas a host starts with --
    // sixty-four -- cannot hold without growing.
    struct Large final : Component
    {
        Large()
            : shape(*this)
        {
            shape.setBacking(PathShape::Backing::Mask);
        }

        void paint(UI::Graphics& g) override
        {
            shape.setPath(rect({0.f, 0.f, 100.f, 100.f}));

            g.setColour(red);
            g.fillPath(shape);
        }

        PathShape shape;
    };

    auto root = Counter {};
    auto large = Large {};
    auto host = ComponentHost {};
    auto reports = 0;

    host.onPathsDropped = [&](int) { ++reports; };

    settle(host, root, 160.f);
    root.addAndMakeVisible(large);
    large.setBounds({10.f, 10.f, 120.f, 120.f});

    auto before = host.getAtlasSize();
    auto first = host.renderToImage(1.f);

    check(host.getAtlasSize() == before, "not grown under the frame's uvs");
    check(large.shape.isEmpty(), "so the shape has no mask yet");
    check(!isRed(first, 60, 60), "and draws nothing on the frame that set it");
    check(reports == 0, "which is not reported as a drop");
    check(host.getLastDroppedPathCount() == 0);

    auto second = host.renderToImage(1.f);

    check(host.getAtlasSize() > before, "grown by the next frame's pass");
    check(isRed(second, 60, 60), "and drawn on that frame");
    check(!isRed(second, 120, 120), "only as far as the path reaches");
    check(reports == 0, "never reported dropped at all");
    check(!large.needsRepaint());
    check(!root.needsRepaint(), "with nothing left owing");
};

namespace
{
// Two siblings, one of which sets the other's path from its own paint(): the
// one that draws the shape is recorded either before the setter or after it,
// depending on which way round they were added.
struct Drawn final : Component
{
    Drawn()
        : shape(*this)
    {
    }

    void paint(UI::Graphics& g) override
    {
        ++paints;
        g.setColour(red);
        g.fillPath(shape);
    }

    PathShape shape;
    int paints = 0;
};

struct Setter final : Component
{
    explicit Setter(Drawn& targetToUse)
        : target(targetToUse)
    {
    }

    void setWidth(float newWidth)
    {
        width = newWidth;
        repaint();
    }

    void paint(UI::Graphics&) override
    {
        target.shape.setPath(rect({0.f, 0.f, width, 10.f}));
    }

    Drawn& target;
    float width = 10.f;
};

struct CrossTree
{
    explicit CrossTree(bool drawnFirst)
    {
        settle(host, root, 64.f);

        if (drawnFirst)
            root.addAndMakeVisible(drawn);

        root.addAndMakeVisible(setter);

        if (!drawnFirst)
            root.addAndMakeVisible(drawn);

        drawn.setBounds({10.f, 10.f, 40.f, 20.f});
        setter.setBounds({10.f, 40.f, 40.f, 20.f});
    }

    ComponentHost host;
    Counter root;
    Drawn drawn;
    Setter setter {drawn};
};

void checkCrossComponent(bool drawnFirst)
{
    auto tree = CrossTree {drawnFirst};

    auto first = tree.host.renderToImage(1.f);

    check(isRed(first, 15, 15), "drawn on the frame another component set it");
    check(!isRed(first, 30, 15));

    tree.setter.setWidth(30.f);

    auto changed = tree.host.renderToImage(1.f);

    check(isRed(changed, 35, 15), "and changed on the frame it was changed");
    check(!tree.drawn.needsRepaint());
    check(!tree.setter.needsRepaint());
    check(!tree.root.needsRepaint(), "with nothing left owing");

    auto paints = tree.drawn.paints;
    auto settled = tree.host.renderToImage(1.f);

    check(tree.drawn.paints == paints, "so the next frame paints nothing");
    check(isRed(settled, 35, 15), "and still draws it");
}
} // namespace

auto tCrossComponentDrawnBefore =
    test("Repaint/aPathAnotherPaintSetIsDrawnWhenItsOwnerCameFirst") = []
{
    if (hasDevice())
        checkCrossComponent(true);
};

auto tCrossComponentDrawnAfter =
    test("Repaint/aPathAnotherPaintSetIsDrawnWhenItsOwnerComesAfter") = []
{
    if (hasDevice())
        checkCrossComponent(false);
};

namespace
{
// A layer capturing a component that sets its own path in paint(). The layer
// has been rendered by the time the frame's pass after the walk runs, so the
// shape reaches it a frame late -- see PathShape.
struct CapturesPaintTimeShape final : Component
{
    CapturesPaintTimeShape()
        : layer(*this)
    {
        addAndMakeVisible(content);
        layer.setContent(&content);
    }

    void resized() override
    {
        content.setBounds({10.f, 10.f, 40.f, 20.f});
        layer.setBounds({0.f, 0.f, 60.f, 40.f});
    }

    void paint(UI::Graphics& g) override { g.drawLayer(layer); }

    PaintTimeShape content;
    Layer layer;
};
} // namespace

auto tPathSetInPaintInsideALayer =
    test("Repaint/aPathSetInACapturedPaintReachesTheLayerAFrameLate") = []
{
    if (!hasDevice())
        return;

    auto root = CapturesPaintTimeShape {};
    auto host = ComponentHost {};
    settle(host, root, 64.f);

    auto first = host.renderToImage(1.f);

    check(!root.content.shape.isEmpty(), "rasterized on the frame that set it");
    check(!isRed(first, 15, 15),
          "but the layer was rendered before that, so it is not drawn yet");

    auto second = host.renderToImage(1.f);

    check(isRed(second, 15, 15), "the next frame renders the layer with it");
    check(!isRed(second, 30, 15));

    root.content.setWidth(30.f);

    (void) host.renderToImage(1.f);
    auto changed = host.renderToImage(1.f);

    check(isRed(changed, 35, 15), "a change arrives the same way");
    check(!root.content.needsRepaint());
    check(!root.needsRepaint(), "and nothing is left owing");

    auto paints = root.content.paints;
    auto settled = host.renderToImage(1.f);

    check(root.content.paints == paints, "so the frame after paints nothing");
    check(isRed(settled, 35, 15), "and the layer still holds it");
};

// A layer's onPaint is invisible to the host, so a path it sets used to leave
// the layer rendered without it and never rendered again. It is rasterized
// after the walk, as one a paint() sets is, and the layer is rendered again on
// the next frame with it.
auto tPathSetInOnPaint =
    test("Repaint/aPathSetInsideALayersOnPaintReachesTheLayerAFrameLate") = []
{
    if (!hasDevice())
        return;

    struct OnPaintOwner final : Component
    {
        OnPaintOwner()
            : shape(*this)
            , layer(*this)
        {
            layer.setBounds({0.f, 0.f, 60.f, 40.f});
            layer.onPaint = [this](UI::Graphics& g)
            {
                ++layerPaints;
                shape.setPath(rect({10.f, 10.f, width, 10.f}));
                g.setColour(red);
                g.fillPath(shape);
            };
        }

        void paint(UI::Graphics& g) override { g.drawLayer(layer); }

        PathShape shape;
        Layer layer;
        float width = 10.f;
        int layerPaints = 0;
    };

    auto root = OnPaintOwner {};
    auto host = ComponentHost {};
    settle(host, root, 64.f);

    auto first = host.renderToImage(1.f);

    check(!root.shape.isEmpty(), "rasterized on the frame that set it");
    check(!isRed(first, 15, 15), "after the layer was rendered without it");

    auto second = host.renderToImage(1.f);

    check(isRed(second, 15, 15), "rendered again with it on the next frame");
    check(!isRed(second, 30, 15));

    root.width = 30.f;
    root.layer.setDirty();

    (void) host.renderToImage(1.f);
    auto changed = host.renderToImage(1.f);

    check(isRed(changed, 35, 15), "a change arrives the same way");

    auto layerPaints = root.layerPaints;
    auto settled = host.renderToImage(1.f);

    check(root.layerPaints == layerPaints, "and then the layer settles");
    check(isRed(settled, 35, 15));
};
