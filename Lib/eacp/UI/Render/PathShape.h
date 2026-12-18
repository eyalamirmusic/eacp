#pragma once

#include "CoverageAtlas.h"

#include <eacp/GPUWidgets/Path/CoverageBatch.h>
#include <eacp/GPUWidgets/Path/PathRasterizer.h>
#include <eacp/GPUWidgets/Path/PathStroker.h>
#include <eacp/GPUWidgets/Path/PathTessellator.h>

namespace eacp::UI
{
class Component;
class MaskCache;

// A vector shape a component draws: the path, the coverage a kernel rasterized
// for it, and the slot of the shared atlas that coverage lives in.
//
// It exists as a member of the widget rather than as an argument to a paint
// call, and that is the whole design. Rasterizing is a compute dispatch, and a
// compute pass can only be recorded *before* the render pass that samples what
// it wrote -- so it cannot happen inside the fillPath call that draws it.
// Setting the path is therefore what schedules the work, and the cost model is
// visible in the API - building a shape is a thing you do when the geometry
// changes, and drawing one is a quad.
//
// The usual place to set it is resized(), or wherever the value the shape
// depends on changes: the host runs everything dirty at the top of the very
// next frame, before anything is painted, so the paint() that draws it already
// sees the new mask.
//
// Setting it inside paint() works too, and is drawn on the same frame: the
// host rasterizes what the walk set once the walk is over, still before the
// pass that draws it, and paints the component once more against the new mask
// -- where setting the same geometry again is free. So it costs the component
// a second paint() on the frames its geometry changes, and nothing on the
// others. Three cases draw one frame late instead, each with the frame after
// it asked for: a shape set while a Layer's captured subtree is being
// recorded, or from a Layer's onPaint, whose layer has already been rendered
// by then; and one the atlas has no room for without moving everything
// already recorded, which is not reported as dropped meanwhile.
//
//   struct Knob final : Component
//   {
//       Knob() : indicator(*this) {}
//
//       void resized() override      { rebuild(); }
//       void setValue(float v)       { value = v; rebuild(); repaint(); }
//       void paint(Graphics& g) override { g.fillPath(indicator); }
//
//       void rebuild()
//       {
//           auto path = GPUWidgets::Path {};
//           ...
//           indicator.setPath(path);
//       }
//
//       PathShape indicator;
//   };
//
// The path is authored in the owning component's own points. The device scale
// is the host's business and applied for you, so the same shape is crisp on a
// Retina display and on a conventional one with nothing in the widget saying so.
class PathShape
{
public:
    // How the shape's coverage is produced. Two answers, because a mask does not
    // scale with the shape it covers: coverage is computed per device pixel and
    // stored, so a shape the size of a document costs the atlas a document's
    // worth of texels. An interface never notices - its shapes are widget-sized
    // and tile rather than stack - and artwork does: a drawing of large stacked
    // shapes asks for several times the atlas and loses whatever arrives after
    // it is full.
    enum class Backing
    {
        // A mask while the shape is small enough to be worth storing one, and a
        // mesh once it is not. What a shape gets unless it is told otherwise,
        // since the threshold is about the atlas rather than about the widget.
        Automatic,

        // Always a mask: exact coverage, at the cost of the shape's own area in
        // the atlas. What a shape wants when its edge is the point of it.
        Mask,

        // Always a mesh where the geometry allows one. A triangulator cannot
        // read every path -- holes, self-crossing contours -- and this is a
        // preference rather than an instruction, so a shape it cannot tessellate
        // falls back to a mask and draws correctly rather than not at all.
        Mesh
    };

    // Registers with the component that draws it, which is how the host finds
    // it to rasterize. The component has to outlive the shape, which holding it
    // as a member gets you.
    explicit PathShape(Component& ownerToUse);
    ~PathShape();

    PathShape(const PathShape&) = delete;
    PathShape& operator=(const PathShape&) = delete;

    // Takes effect at the next rasterization, so setting it before the path is
    // the usual order.
    void setBacking(Backing newBacking);
    Backing getBacking() const;

    // Whether this shape ended up as triangles rather than a mask -- which is
    // worth being able to read, because it is the difference between costing the
    // atlas nothing and costing it the shape's whole area.
    bool isMeshed() const;

    // Whether this shape draws through a mask somebody else rasterized. True of
    // every copy but the first of a shape an interface repeats, and the figure
    // that says how much of the atlas repetition is costing nothing.
    bool isSharingMask() const;

    // The geometry, in the owning component's points. Marks the shape for
    // rasterization at the top of the next frame -- or, called from a paint(),
    // later in the frame being painted; cheap enough to call whenever the
    // geometry actually changes, and nothing else triggers the work.
    //
    // Setting the same geometry again costs the hash of it and nothing else:
    // no dispatch, no repaint of the owner. A resized() may therefore rebuild
    // every path it owns without checking whether it needed to, which is the
    // order that keeps a layout readable.
    void setPath(const GPUWidgets::Path& newPath,
                 GPUWidgets::FillRule rule = GPUWidgets::FillRule::NonZero);

    // The same geometry stroked rather than filled. There is no such thing as
    // rasterizing a stroke here - the kernel fills - so the stroke is turned
    // into the region it covers and that is what the shape holds. See
    // GPUWidgets::strokeToFill, and note its warning about flatness: build the
    // path with a tighter tolerance than a fill would need.
    void setStroke(const GPUWidgets::Path& newPath,
                   const GPUWidgets::StrokeStyle& style);

    void clear();

    // True until a path has been set and rasterized. Drawing one is a no-op.
    bool isEmpty() const;

    // Where the coverage lands, in the owning component's points - the path's
    // bounds snapped out to whole device pixels. Not the path's own bounds:
    // this is the rect the quad has to cover for every partly-covered pixel to
    // be drawn. A meshed shape reports the triangles' own reach instead, which
    // is the path's bounds plus half the feather.
    Rect getBounds() const;

    // The atlas rect the quad samples.
    Rect getMaskUV() const;

    // The triangles, in the owning component's points, for a shape that ended up
    // meshed. Empty for one backed by a mask.
    const Vector<GPUWidgets::MeshVertex>& getMesh() const;

    // True when this shape has geometry and no mask, the atlas having had no
    // room for it. It stays true until the shape is rasterized again, which is
    // what makes it a count of what is missing from the picture rather than of
    // what happened during one frame -- the frame after a drop allocates
    // nothing at all, and the shape is just as absent.
    bool wasDropped() const;

    // Where a point in surface points falls within a device pixel, in eighths
    // of a pixel: the phase a mask drawn there is rasterized at. Eighths so
    // that shapes a hair apart still share a mask, at a cost of at most a
    // sixteenth of a pixel in where the edge lands; a phase that rounds up to
    // a whole pixel is the next pixel's zero.
    static Point pixelPhaseOf(Point position, float scale);

    static constexpr float phaseSteps = 8.f;

private:
    friend class ComponentHost;

    // Allocates a slot and hands the binned path to the frame's batch. No GPU
    // work is recorded here: the batch is dispatched once, after the whole tree
    // has been walked, which is what keeps a hundred paths to one dispatch.
    //
    // Or none of that: a shape whose geometry somebody has already rasterized
    // takes their mask and dispatches nothing at all. See MaskCache for what
    // that costs the shape that published it.
    //
    // `phase` is where the owner's origin falls within a device pixel on the
    // screen, quantized -- see pixelPhaseOf. The mask is rasterized on the
    // screen's own pixel grid, so its quad lands on whole pixels and samples
    // its texels one to one.
    void rasterize(CoverageAtlas& atlas,
                   MaskCache& cache,
                   float scale,
                   Point phase,
                   GPUWidgets::CoverageBatch& batch);

    // Whether this shape holds a mask rasterized at another phase than the
    // one its owner now sits at, which a move by a fraction of a pixel brings
    // about without anything about the shape changing.
    bool isAtOtherPhase(Point wanted) const;

    // The mesh route, tried first when the backing asks for it. False when the
    // shape is small enough to be worth a mask, or when the geometry is
    // something a triangulator cannot read - either way the mask route answers
    // for it, so a refusal here costs the atlas rather than the picture.
    bool buildMesh(float scale);

    // The atlas moved everything, or the display did: whatever was rasterized
    // is no longer where the uv says it is, and the slot it was in belongs to
    // somebody else now.
    void invalidate();

    bool isDirty() const;

    // Marks the shape for rasterization and tells whoever has to record it
    // again: the owner, by repaint(), or the host, when a paint() is running
    // and the frame it is building can still draw the change.
    void changed();

    Component& owner;

    GPUWidgets::Path path;
    GPUWidgets::FillRule fillRule = GPUWidgets::FillRule::NonZero;
    GPUWidgets::PathRasterizer rasterizer;

    // What the geometry above hashes to, so that setting it again can be told
    // from changing it. Meaningless while the path is empty, which is the one
    // state a hash cannot describe.
    std::uint64_t geometryHash = 0;

    Backing backing = Backing::Automatic;

    // The triangles, when this shape is meshed. Non-empty is what says it is:
    // the two routes are exclusive, so a shape holding a mesh holds no slot.
    Vector<GPUWidgets::MeshVertex> mesh;

    // The room reserved in the atlas, kept between rasterizations: a mask that
    // still fits in it stays put, which is what stops a knob being dragged from
    // consuming the atlas one frame at a time. Only while `placed`, which a
    // shape drawing through somebody else's slot is not.
    CoverageAtlas::Slot slot;

    // The key this shape offered its mask to the cache under, or zero. Held so
    // that a change of geometry can take the offer back, the slot behind it
    // being one this shape is about to rasterize into again.
    std::uint64_t publishedKey = 0;
    std::uint64_t publishedGeometry = 0;

    // The pixel phase the mask this shape draws was rasterized at.
    Point phase;

    // Whether this shape's geometry has ever changed under it. One that has is
    // one that will change again -- a knob being dragged, a meter -- and it
    // stops offering its masks, since each offer it cannot take back costs a
    // slot it could have rewritten.
    bool churning = false;

    // Whether the mask this shape draws is one it rasterized or one it was
    // handed. A shape that was handed one holds no claim on the slot.
    bool sharing = false;

    Rect maskUV;
    Rect bounds;

    bool dirty = false;
    bool ready = false;
    bool placed = false;
    bool dropped = false;
};
} // namespace eacp::UI
