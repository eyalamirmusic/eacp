# GPUWidgets

Vector paths drawn on the GPU: a geometry-owning `Path`, analytic coverage
rasterization in compute kernels, CPU tessellation for simple shapes, and the
shaders and clip state the UI tier draws through.

## Path

`GPUWidgets::Path` is the sibling of `Graphics::Path` that keeps its geometry:
sub-paths are stored as flattened polylines, so the rasterizer and the
tessellator read real points. Curves and arcs are flattened as they are added.

```cpp
Path path;
path.addRoundedRect({10, 10, 200, 120}, 16.0f);
path.moveTo({20, 20});
path.cubicTo(40, 0, 80, 120, 120, 40);
path.close();
```

- `setFlatness` is the maximum distance, in path units, between a curve and
  its polyline. The default keeps the error under a tenth of a device pixel
  at a 2x backing scale. Set it before adding curves.
- `transformed`, `applyTransform` and `scaled` map the flattened points, so
  scaling up also scales the flattening error. For a path you will scale by
  `s`, set the flatness to the tolerance you want divided by `s` before
  building it (`AffineTransform::getScaleFactor`).
- Arcs follow `juce::Path`: angles in radians, clockwise from 12 o'clock;
  a reversed pair sweeps anticlockwise and a span of 2 pi or more is a full
  turn. `startAsNewSubPath = false` joins the current sub-path with a line.
  Past 256 turns, whole pairs of turns are dropped: the arc ends where it
  would have, and even-odd fills the same.
- `append` adds another path's sub-paths; under the non-zero rule that is
  the union of the two.
- A fill treats every sub-path as closed.

`AffineTransform` uses SVG's `matrix(a b c d e f)` field order, and
`a.then(b)` applies `a` first.

## Strokes and dashes

`strokeToFill` turns a stroke into a path of overlapping pieces (one per
segment, join and cap), all wound the same way. Fill it with
`FillRule::NonZero`; even-odd would turn every overlap into a hole.
`dashPath` cuts the centre line, so dash first, then stroke:

```cpp
auto dashes = dashPath(path, {.lengths = {6.f, 3.f}});
auto outline = strokeToFill(dashes, {.width = 3.f, .join = LineJoin::Round});
rasterizer.setPath(outline);
```

Strokes need a tighter flatness than fills: offsetting a polyline magnifies
its flattening error. Set it on the source path before adding curves, about
a tenth of the default works well. Dash lengths are measured along the
flattened polyline. An odd dash list is repeated to make it even, as in SVG.

`dashPath` returns the path undashed (solid) when:

- the pattern is empty, sums to zero, or has a negative or NaN length;
- the offset is not finite;
- the whole path would take more than 65,536 dashes and gaps, estimated as its
  length over the pattern's, times the number of lengths in the pattern;
- the path is longer than the largest float.

An infinite length is a dash or gap to the end of the sub-path. Next to one, or
when the lengths add up past the largest float, a negative offset starts at the
pattern's start.

## Coverage rasterization

`PathRasterizer` rasterizes a path's fill into a coverage texture with exact
per-pixel area coverage (no multisampling). Coverage accumulates within a
path, so its own abutting parts meet without a seam.

```cpp
PathRasterizer rasterizer;
rasterizer.setScale(view.backingScale());
rasterizer.setPath(star, FillRule::EvenOdd);

{
    auto compute = frame.beginCompute();
    rasterizer.dispatch(compute);
}

auto pass = frame.beginPass(); // samples rasterizer.getCoverage()
```

`setPath` only flattens and transforms on the CPU; everything else runs on
the GPU. Segments are binned into 16-pixel tiles, so a pixel only walks the
outline near it, and the winding from the left of its tile (the backdrop)
arrives as a single number. A path costs roughly its outline, not its area.
The stages, all per batch:

1. clear the backdrop cells and per-tile counts (`ClearKernel`);
2. count each segment's tiles and scatter its backdrop crossings
   (`BinKernel`, count mode);
3. sum each pixel row's backdrop (`BackdropScanKernel`);
4. prefix-sum the tile counts into offsets (`PrefixSum`);
5. write each segment under each tile it crosses (`BinKernel`, fill mode);
6. compute coverage, one thread per pixel (`CoverageKernel`).

By default a rasterizer owns a texture sized to the path. `setTarget` points
it at a rect of a shared texture instead, which is how `UI::CoverageAtlas`
packs many paths into one atlas.

`setPath` leaves the rasterizer empty, `isEmpty()`, when the path, scale or
phase is NaN or infinite (`Path::isFinite`), or when the coverage is too large
to count: a side above 2^24 pixels, or more cells (a 16-pixel run of one row)
or tile entries than an `int` holds. The device's texture limit is far below
that and is not checked here. A stroke whose width is not finite and positive
is an empty path.

### Batches

A frame drawing more than one path should use a `CoverageBatch`: every
path's segments go up in one set of buffers and all the stages run once for
the whole batch, instead of once per path.

```cpp
batch.begin(atlas.getTexture());
for (auto* shape: dirtyShapes)
    shape->rasterize(atlas, scale, batch); // CPU only: flatten and add

auto compute = frame.beginCompute();
batch.dispatch(compute);
```

Every path added must target the texture the batch was begun with. Sizes
and fill rules can differ per path. End the compute pass before the render
pass that samples the coverage.

`getSegmentTests` and `getEntryCount` repeat the binning on the CPU when
called; they exist for benchmarks and tests.

## Tessellation

`tessellateFill` and `tessellateStroke` ear-clip into plain triangle lists
(no holes or self-intersections; stroke triangles overlap, so draw them
opaque). `tessellateAntialiasedFill` makes a mesh with its own feathered
edge, which costs a few hundred triangles at any size where a coverage mask
costs atlas space in proportion to the area. It returns an empty mesh when
the path is more than one sub-path, crosses itself, has more than 512
points, or cannot be fully ear-clipped; fall back to a coverage mask then.
Pass `1 / scale` as `featherWidth` for a one-device-pixel ramp.

## Clips

`CoverageClip` holds up to two coverage masks and two rounded rects, and a
fragment is multiplied by all of them, so nested clips intersect. `add`
returns false once a kind's slots are full; the caller decides what to do
(`UI::Graphics` narrows its rect clip to the refused region's bounds). A
clip is renderer state: changing it breaks the batch, like the scissor.

`ClipUniforms` (`ClipCoverage.h`) is the shader side, shared by the UI
shapes, meshes, images, layers and glyphs. An empty slot costs the same as
a used one, so a renderer that needs its unclipped path free builds a second
program without the clip uniforms.

## PathView

`PathView` is a `GPUView` that tessellates a path and draws a solid or
linear-gradient fill and a solid stroke. `setCoordinateSpace` stretches a
fixed logical space (like an SVG view box) over the view.
