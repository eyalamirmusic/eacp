# CanvasGPU

`eacp-canvas-gpu` (`eacp::CanvasGPU`) draws what `Canvas::AlphaCanvas` and
`Canvas::ColorCanvas` draw, byte for byte, with the coverage of the general
route and every blend run as EACP compute kernels in 32-bit integers. It is a
separate target so that `eacp-canvas` keeps depending on `eacp-core` alone; it
is built where `EACP_HAS_GPU` is on.

```cpp
auto canvas = CanvasGPU::ComputeCanvas {width, height, CanvasGPU::Backend::device};
canvas.fill(path, Canvas::FillRule::evenOdd);
auto mask = canvas.getMask();

auto colour = CanvasGPU::ComputeColorCanvas {width, height, CanvasGPU::Backend::device};
colour.setFillColor(0.2, 0.4, 0.8, 0.5);
colour.fill(path, Canvas::FillRule::nonZero);
auto bitmap = colour.getBitmap();
```

`ComputeColorCanvas` has `ColorCanvas`'s calls: solid fills of paths, rects
and glyphs (plain and smoothed), strokes in the stroke colour and gradients, in
all 28 blend modes, `setAlpha`, clips, `save` and `restore`, and transparency
layers (`beginLayer`, `endLayer`; Layers, below), and shadows from all of them
(`setShadow`, `clearShadow`; Shadows, below), and images (Images, below). `fillMasks`,
`drawTexels` and `drawSampled` are its own (Masks from a texture, below). The bitmap
always keeps its alpha (`BitmapAlpha::premultiplied`); in normal, copy and clear,
without layers, the bytes are also those of the `opaque` format.

Both canvases stroke as the CPU canvases do when the stroke is a fill: the
device-space outline of `Canvas::deviceStroke` filled with the non-zero rule.
A line at most one pixel wide (`DeviceStroke::thin`) is drawn as the CPU
canvases draw it, a pixel column at a time (Thin strokes, below).

`Backend::device` runs the kernels on `GPU::Device::shared()` (Metal, Vulkan or
D3D12); `Backend::executor` runs the same kernels on EACP's CPU interpreter.
Canvases on the device belong to its owning thread, the main one, and share one set
of prepared kernels, freed with the last canvas: the first canvas pays for them.

## In a frame

`ComputeColorCanvas::drawInto(frame)` shows the canvas without reading its pixels
back: a pass of its own over the frame's target, a canvas pixel to a pixel from
the top left, premultiplied and transparent outside the canvas. In a component
tree that is a transparent `UI::GPUComponent`:

```cpp
struct CanvasComponent final : UI::GPUComponent
{
    CanvasComponent() { setTransparent(true); }
    void render(GPU::Frame& frame) override { canvas.drawInto(frame); }

    CanvasGPU::ComputeColorCanvas canvas {
        320, 200, CanvasGPU::Backend::device};
};
```

Draw on the canvas where no frame is open, then `repaint()` the component.
`drawInto` submits pending drawing ahead of the pass that shows it, and waits for
the GPU only where the drawing itself has to (Waiting for the GPU, below); `flush()`
waits for all of it. Making a canvas or drawing on one
inside `render()` needs a `GPU::Frame::Pause` around it.

## What runs where

- On the CPU, in `eacp-canvas`: flattening, clipping and snapping the edges and
  stepping them into `EdgePiece`s (doubles, then 64-bit integers), and the two
  rectangle routes (`coverageOfBox`, `coverageOfFillRect`): the coverage of each
  column and each row of `rasterizeBox` and `rasterizeFillRect`, one word a line
  uploaded. The paint kernels cross them per pixel as `Canvas::crossedCoverage`
  does, so a rectangle's work on the CPU follows its sides, not its area.
- `CoverageKernel`, one thread per pixel row, resumable (below): the result of
  `accumulateCoverage` of `Coverage.cpp`: the slab boundaries (every piece end
  and every crossing of two pieces), the crossings of each slab sorted by the
  same keys, the runs where the winding changes between inside and outside,
  their column crossings, and cover and area per column, then
  `min(floor(256 * area), 255)`.
- `PaintKernel`, one thread per pixel, at most `PaintKernel::paintPixels`
  (2^21) pixels a dispatch: the clip multiplied in, and the fill landed on a
  canvas of one `uint` per pixel. The alpha canvas lands it source-over,
  `src + dst * (255 - src) / 255`; the colour canvas holds premultiplied RGBA
  packed in the `uint` (red in the low byte) and blends by the integer
  formulas of `ColorCanvas`, the colour converted once per fill on the CPU by
  `Canvas::premultiply`, every intermediate below 2^24.
- `AdvancedPaintKernel` takes the place of `PaintKernel` for a colour fill in
  any mode but normal, copy and clear, with the same bindings, coverage and
  clip. A canvas builds its pipeline at the first such fill.

`BlendKernels.h` holds the blends of the paint and gradient kernels:
`basicBlend` and `advancedBlend`, `Canvas::blend` on packed pixels, and
`basicShadingBlend` and `advancedShadingBlend`, `Canvas::blendShading`: the
global alpha first, then `sourceIn`, `sourceOut` and `destinationOver` rounded
once, `destinationIn` and `destinationAtop` as `advancedBlend` at the coverage,
and every other mode as `advancedBlend` of the source faded by the coverage. All
are in 32-bit integers, signed where a mode's terms can go below zero. The
largest terms are the separable modes' products of three bytes and the soft light change, below 2^25, and the
HSL modes' ratios with 16 fraction bits, whose product with a channel stays
below 2^26. Divisions truncate toward zero and right shifts are arithmetic, as
on the CPU; a divisor that may be zero is raised to one where the quotient is
not used. `runBlendArithmetic` and `runShadingArithmetic` run one blend per
thread for the tests.

The clip follows `ClipRegion` on both canvases. While every clip is an
axis-aligned box the clip is a rect: box and `fillRect` fills are cut against
it on the CPU (`coverageOfBox` and `coverageOfFillRect` with the rect) and paint
unclipped, and any other fill is multiplied by the rect's mask rounding down.
Under any other clip a box or `fillRect` fill is multiplied rounding down and
any other fill to nearest, `(a * b + 127) / 255`. A box clip while the clip is
still a rect replaces the mask with the rect's; any other clip multiplies the
mask to nearest.

The clip masks live in **clip slots**, one word per pixel each, in one buffer,
so fills under different clips share a batch. `save` shares the current slot
and `restore` returns to the saved one, neither touching the GPU. A clip
writes its slot in place unless a saved state shares it; then it multiplies
into a free slot, growing the buffer (the next submission copies the words before
it and zeroes the rest on the GPU, before its passes) up to
`CoverageLimits::clipSlotWords` words (2^24) and at most `largestSlotCount`
(64) slots. With no slot free, the oldest saved slot other than the current
one is read back to the CPU and freed (`CoverageStatistics::clipSpills`), and
its `restore` writes it into a slot again. Each slot keeps the box outside
which it is zero, and a clip paints only that box and its own window, so a
small clip costs its own pixels, not the canvas.

## Layers

`beginLayer`, `beginLayer(rect)` and `endLayer` follow `ColorCanvas`
(`Lib/eacp/Canvas/README.md`, "Transparency layers"). They only add paints to the
batch: neither submits it nor reads anything back.

- The canvas is **surface** 0. A layer takes the smallest free surface that holds
  its box, or a new one of a power of two words, and gives it back when it ends,
  so layers after each other share buffers, also within one batch. The box's
  pixels are packed from word 0.
- A kernel finds canvas pixel (x, y) in its target at word `base + y * width + x`,
  wrapping at 2^32, so a box may lie anywhere on or off the canvas.
- `ClearKernel` zeroes the box when the layer begins. `LandingKernel` (normal, copy
  and clear) and `AdvancedLandingKernel` (every other mode) blend it onto the
  target below when it ends, over the part of the box where the clip's slot can
  be other than zero. Each of the three pipelines is built at first use.
- Fills paint the part of their window inside the box. General paths, glyphs and
  thin strokes are flattened and stepped from the box's corner, and gradients run
  in its coordinates.
- A clip slot holds a **frame**: the whole canvas, or in a layer that reaches past
  it, as one that casts a shadow may, the least box around the two. Slots of
  different sizes lie after each other in the clip buffer. A clip restored across a
  layer's start or end whose frame does not hold the target is put in a slot that
  does: a rect drawn again, any other copied on the GPU. A gradient reads its slot
  from the box's corner on.
- A landing blends by `advancedLayerBlend` where `landsByLayerRule` says so, and
  as a shading otherwise. The rule depends on the clip's partial pixels only for
  `destinationAtop` at alpha 1: the canvas then draws the clips again on the CPU
  (`Canvas::ClipRegion`), which costs a mask of the canvas for each.

`CoverageStatistics::layers` counts them. `runLayerArithmetic` lands one pixel a
thread for the tests.

## Shadows

`setShadow` follows `ColorCanvas` (`Lib/eacp/Canvas/README.md`, "Shadows"): the
shape rasterizes in `shadowedShapeBox`, its shadow lands first as a solid fill of
blurred coverage through the clip, then the shape from the same coverage. Without a
shadow no kernel is built, no pass is added and no buffer is taken.

- The shape is drawn once, opaque white and unclipped, on a **caster**: a surface
  like a layer's that stores only the pixels the shape's window can touch, so a
  small shape on a large canvas costs its own pixels. A layer casts from its own
  surface when it ends, from the box around what was drawn on it.
- `planShadow` lays out the blur and `RowBlurKernel`, then `ColumnBlurKernel`, one
  thread per output pixel, sum the source's bytes by the weights of
  `Canvas::shadowWeights`, computed on the CPU and uploaded, `(sum + 8192) >> 14`.
  Only the rows and columns that reach a pixel inside the clip are computed. The
  output is coverage in the batch's coverage words, which `PaintKernel` or
  `AdvancedPaintKernel` paints like a fill's. Without blur the first pass alone
  moves the coverage.
- The shape is painted the same way, from the caster's alpha. One that took a
  rectangle route is drawn again through the clip instead, as on the CPU.
- A shadow joins the batch, with no submission or readback of its own. A blurred
  pixel costs `1 + (2 * reach + 1) / 4` units of `submissionFuel`; a shadow beyond
  one submission runs alone, each pass in as many as it takes, so no dispatch
  exceeds one submission's fuel. Both pipelines are built at first use.

A gradient is its own caster: the gradient kernel draws its colours, without clip or
global alpha, onto a surface of their own, over the pixels of `shadowedShapeBox`
within the target that can cast on the clip, and their alpha is cast as a layer's.
The gradient then draws through the clip, its dither tile also starting at the
corner of that box (`GradientPaint::shadowBox`, `PreparedGradient::caster`). A
gradient the kernel refuses casts nothing either.

An image's caster is made on the CPU: `Canvas::ImageCaster`, or
`Canvas::TransformedImageCaster`, samples its alpha as for `ColorCanvas`, over the part
of `shadowedShapeBox` that the image touches, or of the clip's pixel box where that part
is over `ComputeCanvas::largestPixels`. The coverage of the pixels that can cast on the
clip is uploaded, a word each, among the batch's uploaded words, and `RowBlurKernel`
reads it there. The image then draws through the clip, an upright one that is not
averaged down with its rows cropped to `shadowedShapeBox`. An image that is refused casts
nothing either.

Drawing throws `std::length_error` where a shadow needs a shape or a layer over more
than `ComputeCanvas::largestWidth` columns or rows.

A box or `fillRect` with a shadow, not on whole pixels, under a rect clip that is
not either, is worked out on the CPU over the whole canvas.

`CoverageStatistics::shadows` counts the shapes, gradients, layers and images drawn with
one.
`runShadow` is `Canvas::castShadow` on the kernels, for the tests.

## Images

`setInterpolation` and `drawImage` follow `ColorCanvas` (`Lib/eacp/Canvas/README.md`,
"Images") at every quality, in every blend mode, at any global alpha, through any clip,
with a shadow (Shadows, above) and in layers. An image is upright when its transform
only moves it and scales it by positive factors, and else transformed: rotated,
sheared, mirrored or turned by quarters.

`drawImage` returns false, with the canvas as it was, for:

- an image beyond the limits (`fitsImageLimits`), whatever the clip leaves of it:
  - its samples, ten words for each sample along an axis that `medium` or `high`
    averages down and those of its pixels, together at most
    `ComputeCanvas::largestPixels` (2^26) words. The pixels of an upright image count
    two words for each column and row of the target; those of a transformed one a word
    for each pixel of the box around it within the target, and nine for each row. Of an
    upright image that is not averaged down only the samples uploaded for the whole
    target count, so one of any size can be drawn small at `none` and `low`; one of
    16384 by 4096 samples is refused at `medium` and `high`, or transformed;
  - the output of its reductions, the image with its columns reduced and then with its
    rows reduced, at most as many words again;
  - an axis averaged down at most `ComputeCanvas::largestWidth` (524287) samples;
- what `ColorCanvas` refuses, a transform without an inverse among them.

`Canvas::ImageSampler` does the set-up of an upright image on the CPU, as for
`ColorCanvas`, and `Canvas::TransformedImageGrid` that of a transformed one. `planImage`
packs it into the words that each draw uploads; nothing is kept between draws. For an
upright image (`ImageWords`):

- nine coverages: of the first, inner and last columns in the first, inner and last
  rows of the pixels drawn. Only the outer ones can be partly covered;
- the tap of each column, then of each row, in two words: the sample's index, then
  the neighbour's index above three bits of shift, 0 for no neighbour.

For a transformed one (`TransformedImageWords`):

- four words for each axis of the image: the 64-bit step between columns, the number of
  samples and the largest shift that mixes a neighbour in;
- nine words for each row of the box around the pixels drawn: the columns the image
  touches and those it covers wholly, where the row's edge pixels start, and the 64-bit
  position of each axis in the box's first column;
- one word for each edge pixel, those touched but not covered wholly: the coverage in
  eight bits, then two bits for each axis with the end of the image that cuts through
  the pixel, if one does.

Then for both:

- for each axis averaged down, the `Canvas::AxisReduction` that `ColorCanvas` uses:
  three words for each reduced sample read (its first source sample, their count and
  the first one's weight), then the weights in 16384ths, a word each;
- the image's own samples, copied with their straight alpha, from the first to the
  last column and row read, so a clip that hides part of an image shrinks its upload.

An upright image that is not averaged down uploads only the rows that its taps read,
and only the columns when these are at most half of those between the first and the
last; the taps count the rows and columns uploaded. An 8000 by 6000 image drawn over 400
by 300 pixels uploads 400 by 300 samples. Transformed and averaged down images upload
the samples between those read too.

The kernel that reads an uploaded sample premultiplies it as `Canvas::ImageRows` does,
before any mixing or averaging: `FirstReductionKernel` for an image averaged down, the
image kernels (`samplesAreStraight`) for any other.

`medium` and `high` average the samples down in a pass for each axis reduced
(`ImageReductionKernels.h`), columns first, one thread per reduced sample, in 32-bit
integers. `FirstReductionKernel` reads the uploaded samples and
`SecondReductionKernel` the first's output; both write packed pixels among the batch's
coverage words. The last pass raises alpha at `high`. A thread costs a unit of
`submissionFuel` and one more for every four samples it averages, by the longest span
of its pass. Only the columns and rows that the taps read are reduced, over all the
source rows those need.

`ImageKernel` (normal, copy and clear) and `AdvancedImageKernel` (every other mode),
one thread per pixel, mix the neighbouring rows, then the columns, in integers as
`Canvas::mixSamples` does, multiply the coverage by the clip's, rounded down, and
blend as a landing does (`advancedLanding`): by the layer's rule only for an unscaled
image at whole pixels. `TransformedImageKernel` and `AdvancedTransformedImageKernel` do
the same for a transformed image, over the box around it, always by the shading's rule.
They step each axis's position in 64 bits (`WideArithmetic`), the row's start plus the
column times the step, and find its tap as `Canvas::ImageStepping::tapAt` does. A pixel
covered wholly has coverage 255, an edge pixel its word's, and any other none. Each
pipeline is built at first use.

An image joins the batch, its words among those uploaded, while these stay within
2^24 and its pixels and reductions within the paint budget; a larger one flushes the
batch and reduces and paints in submissions of its own. `CoverageStatistics::images` counts them.

## Masks from a texture

`ComputeColorCanvas::fillMasks(texture, masks)` fills a list of masks from an
`R8Unorm` texture, such as the glyphs of a run of text from their atlas, in the fill
colour and under the clip, global alpha, blend mode, layers and shadow in force:

```cpp
auto glyphs = Vector<CanvasGPU::MaskPlacement> {
    {.sourceLeft = 16, .sourceTop = 0, .width = 8, .height = 12, .left = 40, .top = 30}};

if (!canvas.fillMasks(atlasPage, glyphs))
    return;
```

- A texel is the coverage of one canvas pixel, counted from the top left: masks land
  on whole pixels, neither scaled nor filtered. A mask blends as a glyph's outline of
  that coverage does, and masks that overlap blend one after another.
- The parts of a mask outside the texture or the canvas are left out.
- It returns false, with the canvas as it was, on `Backend::executor` and for an
  invalid texture, one of another format, or one that is not plain 2D.
- With a shadow the list casts a single one, of all its masks together, under them.

**When the texture is read.** The canvas keeps the texture's address in the batch and
reads the texels in the submission that holds the masks. Drawing submits the batch
when it is full, `drawInto` submits what is left without waiting for the GPU, and
`flush`, `getBitmap` and `statistics` submit it and wait. So commit the texels a list
needs before `fillMasks`, and before changing or destroying the texture call
`drawInto`, or outside a frame `flush`. A batch may read any number of textures.

`MaskPlan` lays out up to 256 masks, and `MaskCopyKernel`, one thread per texel, copies
them all in one dispatch into the batch's coverage words, a byte each, where
`PaintKernel` or `AdvancedPaintKernel` reads them like a fill's. Its records, six words a
mask, are among the uploaded words, and a thread finds its own by a binary search.
Masks with none before them that they overlap have depth 0, others one more than the
deepest of those. The masks of a depth share **windows**, each painted by one dispatch,
while a window's words are at most four for each texel plus 2^14; the windows are zeroed
first, unless the masks fill them, and painted by increasing depth. Lines of masks that
are apart take a clear, a copy and a paint or a few; where each mask overlaps the one
before it, a line takes a paint for each. A mask larger than 256 pixels along a side is drawn
in tiles. A texel, a word zeroed and a pixel painted cost a unit of `submissionFuel` each.

### Colours from a texture

`ComputeColorCanvas::drawTexels(texture, texels)` takes the same placements in an
`RGBA8Unorm` or `BGRA8Unorm` texture of straight alpha, such as an atlas of colour
glyphs. Each is drawn as `drawImage` draws the same pixels unscaled, under the clip,
global alpha, blend mode and layers in force and whatever the fill colour;
`CoverageStatistics::images` counts the calls. What `fillMasks` refuses or leaves out, and when it reads the texture, holds here.

With a shadow the list casts a single one, of all its texels together, under them. Masks
and texels drawn by turns cast a shadow for each call, over what the calls before drew.

`MaskCopyKernel` copies the texels to words of the batch's coverage, whole pixels here,
and `ImageKernel` or `AdvancedImageKernel` reads them there as an image's samples, by
taps that map each pixel to its own texel. In `BlendMode::normal`, where a clear pixel
changes nothing, texels share windows as masks do. In any other mode each placement is
copied and painted on its own.

### Images from a texture

`ComputeColorCanvas::drawSampled(texture, image)` stretches part of such a texture over
any rectangle of the canvas, as a textured quad drawn with a linear, clamped sampler:

```cpp
auto image = CanvasGPU::SampledImage {.source = {0, 0, 256, 256},
                                      .destination = {10.5, 20, 64, 64},
                                      .tint = {1.f, 1.f, 1.f, 0.5f}};

if (!canvas.drawSampled(photo, image))
    return;
```

- `source` is in texels and `destination` in canvas pixels, both from the top left. A
  negative source width or height mirrors; a source past the texture repeats its edge.
- It draws the pixels whose centres the destination holds, whole; clip for soft edges or
  rounded corners.
- `transform` maps the destination to canvas pixels, y pointing down in both, so
  `{cos, sin, -sin, cos, x, y}` turns clockwise on the screen. Where the sides stay along
  the axes, mirrors and quarter turns included and slants under 1/1024 pixel left out,
  the rule above holds. At any other angle the edges are smooth, with the coverage a
  `fill` of the outline has.
- With `hasSmoothEdges` off, an image at such an angle has no edges of its own: it fills
  the box around it, carrying on its outermost texels. Clip to a shape within the image,
  which then has the one edge, where a clip along a smooth edge would fade it twice.
- The mip level is `log2` of the texels a pixel steps over along the axis that steps
  farther, from 0 to the last level the texture has, and is mixed between two levels.
- `tint` multiplies each texel, alpha included, then `mix` pulls its colour towards its
  own by its alpha. The result is rounded to bytes of straight alpha before the global
  alpha, clip, blend mode and shadow, which apply as to `drawTexels`.
- `texelAlpha` says how the texels carry their alpha: `straight`, the default;
  `premultiplied`, as in a texture that was rendered to; or `opaque`, whose alpha is taken
  as 1 and colour as it is. The last two stay premultiplied throughout and are rounded to
  bytes of premultiplied alpha, a colour above its alpha cut to it.
- A multisampled render target is read as its resolved picture.
- `tint` and `mix` are straight colours for every kind, so an opacity is a tint of
  `{1, 1, 1, opacity}`. For premultiplied texels a tint alpha above 1 counts as 1.
- The sampler clamps at the texture's edges, not the source's: at the edge of content
  that fills only part of a texture it mixes in the texels beside it. With smooth edges it
  stays half a texel within the source, of the coarser mip level in use, so only a level
  whose texels cross the source's edge brings in what lies beside it.
- A NaN or infinite value, an empty destination, a transform with no inverse or a tint of
  no alpha draws nothing. What `fillMasks` refuses, and when it reads the texture, holds
  here.

Whole straight texels on whole pixels, untinted, go through `drawTexels`. For the rest
`TextureSampleKernel`, or `PremultipliedSampleKernel` for the other kinds of alpha, takes
the place of `MaskCopyKernel`: only the pixels within the
canvas and the clip's box are sampled, in the same tiles and at the same cost.

An upright or mirrored result is drawn as its mapped rectangle. Any other takes
`TransformedTextureSampleKernel` or `TransformedPremultipliedSampleKernel`, which step the
texture coordinates along both axes. A result with smooth edges is also clipped to its
outline for the one draw, in a clip slot of its own: one more fill's coverage, over the
rows shown, and its paint into the slot.

## Windows and batches

A fill's coverage can be other than zero only in its **window**: the rows that
hold pieces, and the columns from the leftmost piece to the rightmost (to the
right edge when a slab of some row winds inside right of every piece, as a row
cut by the top or bottom of the bitmap can). The kernel clears and resolves
only the window's columns and writes the window's coverage packed; a fill
paints only its window, and a clip, which also clears what lies outside it,
paints its window and the part of its slot that was not zero, with zero
coverage outside the window. A rectangle route's window is its nonzero box, whose
columns and rows are uploaded.

Fills wait in a batch. One submission covers the rows of every fill in it,
each fill's coverage in its own words, and the paints follow in order once
every row has finished. A fill joins the batch while one submission can still
grant each of the batch's rows one unit of fuel, the batch paints at most
`submissionFuel` pixels and its rows' scratch fits `scratchWords`, up to 1024
fills; otherwise the batch is submitted first. A fill beyond one submission on
its own runs alone, its paint in submissions of at most `submissionFuel`
pixels. `getMask`, `getBitmap` and `statistics` submit the batch first, as does
reading a clip slot back.
Buffers grow as needed and are kept.

## Bounded submissions

No submission may run long, whatever the path: a GPU watchdog (two seconds on
Windows) removes a device whose command list runs longer. The coverage kernel
is therefore a state machine that a thread runs for a granted amount of
**fuel** and then leaves, its 32 state words in a buffer, for the next
submission to resume. A loop iteration is one step, or several where one phase
of a slab ends and the next begins, and each step costs fuel by what it does
(`CoverageCost`): 1 for a plain step, 40 per 64-bit division, so a
pair of pieces that may cross costs 201 (`pairStep`, the largest step), a
tested pair that cannot (y extents not overlapping) 2. A piece's x at one of
its own ends takes no division, so keeping or adding a piece to a slab costs 41
only when the slab's top lies strictly inside the piece, and a flushed run 40
for each of its ends that does. A thread stops once its fuel is spent, so it
overruns its grant by less than one step.

The phases are those of `accumulateCoverage` with the same results: piece
ends, the crossings, a heapsort and dedup of the boundaries, then per
slab the active pieces carried over from the last slab (their x at the slab's
top found once), the pieces whose lower end is the slab's bottom added in that
order (sorted on the CPU), an insertion sort of the active crossings by (x
sum, x at the bottom, x at the top, direction, piece), and the winding walk,
whose runs each lie within one column, as every piece does. No phase scans all
the pieces per slab: a slab costs its phase changes, the pieces of the slab
before it and the pieces that start in it.

The crossings are found by a sweep over the row's pieces sorted by their left
end (`coveragePairs`, on the CPU): a piece is tested against those after it
until one starts at or right of its right end. Two pieces whose x extents only
touch add no boundary: the x of a point on a piece is rounded within the
piece's extent, so the pieces' x difference never takes both signs, and only a
change of sign is a crossing.

For each fill, the CPU computes for every row an upper bound on its fuel from
the real loop bounds (`coverageWorkBound`: the pairs the sweep tests, the
crossings `coveragePairs` allows, the boundaries, the pieces spanning each slab
and the columns of the window) and plans the submissions. `coverageSlabs` counts
the pieces spanning each slab between the pieces' ends; each crossing is taken
to split the deepest slab. A piece cut by `c` slab boundaries strictly inside it
takes at most `3c` divisions: one for its x there, and one each for a run
ending and a run starting there.

- every unfinished row gets what its bound still allows, at most `threadFuel`
  (2^16); when those grants together exceed `CoverageLimits::submissionFuel`
  (2^23), at most an equal share of it;
- a submission holds rows only while their grants, each with one step of
  overrun, and its painted pixels, one unit each, add up to at most
  `submissionFuel`; paints join the first submission only when its grants
  cover every row's whole bound;
- each submission is one command buffer, so a watchdog times each on its own;
  the kernel's count of the fuel each row spent comes back with its state, and
  the CPU checks it against the grant and the row's bound, throwing
  `std::logic_error` if either is exceeded.

On an Apple M4 Max a thread spends 2^16 fuel in about 25 ms and a full
submission takes at most about 50 ms; the limits leave a wide margin below
two seconds on slower GPUs, and `CoverageLimits` can tighten them.

`CoverageStatistics` counts the submissions, the largest grant, thread use,
submission bound and use and the longest submission, and where the time went:
edges on the CPU, planning, uploads, GPU time where the API reports it, and
state readback.

Pixel buffers hold at most `ComputeCanvas::largestPixels` (2^26) pixels, so
uploads, reads and paint dispatches stay small too.

## Waiting for the GPU

On the device a submission whose grants cover the whole bound of every row still
unfinished is left running, as is one that only paints: a row granted its bound
finishes, and it cannot run out of room for crossings, because the kernel tests the
pairs `coveragePairs` counted by the same comparison. The state of the last nine row
uploads is kept, and `getMask`, `getBitmap` and `statistics` check it; a
submission older than that is counted in `CoverageStatistics::uncheckedSubmissions`.

The words the CPU writes for a submission go to memory no submission in flight reads
(`RotatingBuffer`). `SubmissionQueue` bounds what is in flight: at most 8 submissions
and 64 MiB of uploads, unless one batch alone uploads more; the memory kept for reuse
beyond the buffers in use is at most 64 MiB too. Drawing past either limit waits for
the oldest submission.

Drawing also waits:

- for each coverage submission that cannot grant every row its whole bound;
- to move a saved clip to the CPU and back when the clip slots run out.

`CoverageStatistics::blockingWaits` counts the waits made while drawing.

## Thin strokes

A thin stroke follows `Hairline.h`: `hairlineStroke` builds its segment and
rectangle records on the CPU, and the kernels give the bytes of
`hairlineCoverage`.

- The records (24 words each), the per-stroke width table (`floor(v *
  width)`, 257 values) and a prefix of the items per record are uploaded with
  the batch. A segment's items are its columns, a rectangle's its pixels.
- `HairlineKernel`, one thread per item: the thread finds its record by binary
  search over the prefix, walks the column's rows (at most six) with the
  integer profile of `Hairline.h` and adds into four words per pixel of the
  stroke's window: a whole column's `table[value]` by `atomicMax` into the
  largest and `atomicAdd` into the sum, an end column's value into the end
  sum.
- Curved parts are 1-pixel ribbons: each contour is filled by the coverage
  route of an ordinary fill, its coverage added into a fourth word
  (`PaintKernel` ribbon mode).
- `PaintKernel` resolves the words of each pixel, `min(255, largest + ((sum -
  largest) >> 2) + ends)` plus `table[min(ribbon, 255)]`, clamped to 255, zeroes
  them, and clips and paints as any fill.

The bounds are those of fills: an item costs `CoverageLimits::hairlineItemCost`
(16) units of `submissionFuel`, so a stroke of many segments or dashes spreads
over as many submissions as it needs, and the resolve of a large window is
split by pixels. The four words per pixel live in one buffer of at most
`CoverageLimits::hairlineWords` (2^24) words; a stroke whose window needs more
is drawn in bands of rows, each with only the segments and ribbons reaching
it, and a window whose single row needs more throws `std::length_error`.
Strokes share a submission while their items and windows fit.

## 64-bit arithmetic in 32-bit words

The EDSL has no 64-bit integer, and `Coverage.cpp` needs one in four places: a
piece's x at a height, `x0 + roundDiv((x1 - x0) * (y - y0), y1 - y0)`; the
height where two pieces cross, `lo + roundDiv(dLo * (hi - lo), dLo - dHi)`; a
boundary's height at a column, `ya + roundDiv((yb - ya) * (x - xa), xb - xa)`;
and the area sums, `dy * (xu + xv - 2 * column)` added per column, then the
doubled area `cover * 2^21 - area` shifted right by 33.

A 64-bit value is a `UInt2` (low word, high word) in two's complement:

- the product of two `Int`s is that of their magnitudes from four 16 x 16-bit
  partial products, `a0 b0 + 2^16 (a1 b0 + a0 b1) + 2^32 a1 b1`, the middle
  terms' carries folded into the high word, and negated (`~low + 1`, the
  high word `~high` plus the carry) when the signs differ;
- a sum adds the low words and carries `low < a.low` into the high words;
- a 64-bit value times an `Int` (`multiplyWide`) adds the partial products of
  both words;
- `roundDiv(n, d)` takes the divisor as a 64-bit magnitude and a sign, negates
  the numerator for a negative divisor as `FixedPoint::roundDiv` does, and
  divides the magnitudes: a divisor below 2^32 divides the high word natively,
  then the low word by restoring division with the remainder's 33rd bit
  carried; a larger divisor has a quotient below 2^32, found by restoring
  division from the top. It turns the truncated quotient into the floored one
  for a negative numerator, and adds one when `remainder >= divisor -
  remainder`, which is `floor((2n + d) / 2d)` without forming `2d`;
- the value's top bits are the high word shifted arithmetically.

x on the 2^-20 grid, crossing divisors and the sort key's x sums are all
64-bit, so the width is bounded only by the pieces, whose x in 1/4096 pixel is
an `int32`: at most `ComputeCanvas::largestWidth` (524287) pixels, and no
tiling is needed. Tiles would not save work either: a crossing outside a tile
still splits the runs of pieces reaching into it, so each tile needs its
rows' every piece. The other bounds:

- Height: any up to `largestWidth`; each row works within its own 2^20 units of
  height, and a piece's y in 1/4096 pixel must fit an `Int`.
- Pixels: at most `ComputeCanvas::largestPixels`, 2^26.
- Coordinates: any; `eacp-canvas` clips edges to the bitmap before they reach
  the kernel.
- Per row, cover sums of up to 2^11 full-height boundaries; the area of a
  column, at most 2^41 per boundary, is kept in 64 bits.

## Limits

One thread walks a whole row: a row of n pieces with c pairs that may cross
(x extents meeting, y extents overlapping) costs O(n^2) cheap pair tests,
O(c) divisions for the crossings, and per slab the active pieces, and its
scratch is `2n + c + 10n + 3 (columns + 1)` words for the window's columns.
Rows run in groups whose scratch fits `CoverageLimits::scratchWords` (2^24
words); a single row above that throws `std::length_error` (with every pair
crossing, near 5,800 pieces in one row; a row of near-horizontal curve pieces,
whose pairs mostly do not meet, stays far below it). Long rows are slow rather
than unbounded: a thread advances about 2.6 million fuel a second on an M4
Max, so a 6200-pixel row crossed by near-horizontal curves takes tens of
seconds over thousands of short submissions, where the CPU rasterizer takes
milliseconds.

Ordinary scenes are faster than the CPU rasterizer on an M4 Max: a page of
2,932 glyphs at 26 pixels in about 0.1 s against 2.6 s, 300 mixed shapes at
1080p in about 0.12 s against 0.38 s. Flattening and stepping edges on the CPU
then takes the largest share of the time.

Every scratch index must stay inside the row's own words, even in a branch
whose value is discarded (both operands of `||` are evaluated): D3D12 binds
the buffers as root descriptors, with no bounds check, and a read outside
them can remove the device. The same holds in a phase the thread is not in:
a piece number is clamped to the row's pieces before it indexes `pieces` or
`scratch`, a row without pieces reads record 0, and `pieces` holds at least
one `uint4`. The paint kernel's pixel stays inside its rectangle for threads
past the count.

Where crossings in a slab tie on all of (x sum, x at the bottom, x at the top,
direction), the kernel keeps them in piece order, and `Coverage.cpp` breaks
the same ties by the same piece number. Such ties are pieces of one direction
that meet at both cuts of the slab; which of them carries a run decides the
line its boundary is flushed along, so a different order changes bytes.

## Gradients

`GradientKernels.h` draws `ColorCanvas`'s linear and radial gradients in
32-bit integers. `ComputeColorCanvas::drawLinearGradient` and
`drawRadialGradient` draw through it, and return false with nothing drawn for a
gradient the kernel refuses.

```cpp
auto paint = CanvasGPU::GradientPaint {.clipBox = canvas.getClipPixelBox(),
                                       .clipped = true,
                                       .globalAlpha = alpha,
                                       .mode = mode};
auto prepared = CanvasGPU::prepareRadialGradient(
    stops, c0, r0, c1, r1, extent, transform, paint, width, height);

if (prepared.status == CanvasGPU::PreparedGradient::Status::draws)
    renderer.draw(prepared.draw, packedPixels, clipWords, width, height);
```

`prepareLinearGradient` and `prepareRadialGradient` do the set-up on the CPU
with `planLinearGradient` and `planRadialGradient`, as `ColorCanvas` does:
the ramp, the cells' coefficients, the dither tile's origin. They return a
`GradientDraw` (a record of `gradientRecordWords` words, the ramp's words, the
rectangle of the clip's pixel box and the cost of a pixel), or
`drawsNothing` where `ColorCanvas` draws nothing, or `unsupported` with a
reason. `GradientPaint` holds the clip's pixel box and whether to read the
clip's coverage, so no mask is needed on the CPU. Pixels of the box without
coverage stay as they were.

`GradientKernel` draws normal, copy and clear and `AdvancedGradientKernel` every
other mode; a canvas or renderer builds the second one's pipeline at the first
such gradient. Each runs one thread per pixel of that rectangle with the same
steps for every pixel:

- linear: t times the cell count as `atOrigin + perColumn x + perRow y`, two
  64-bit products and sums with 32 fractional bits;
- radial: four affine values rounded from 40 to 24 fractional bits, three
  squares and their sum `Wx^2 + Wy^2 - S^2` in 96 bits, then the square root
  in 48 digit steps or, where the circles touch inside, the quotient by `B` in
  47 restoring steps, and the first root that its radius, the ends and the
  extent allow;
- the cell, `(p - p / 256N - tolerance) >> bits`, the division by `256N`
  (below 2^30) truncating toward zero in 32 restoring steps; the ramp entry,
  the dither rank of the pixel's tile column (`x`, the constant-row columns,
  or halved columns over a range of rows), the global alpha, and the blend
  against the clip's coverage, as `blendShading`.

The helpers (`GradientArithmetic`: 64- and 128-bit sums, products, square
root, quotient, division) are `GPU::ShaderFunction`s that
`GradientArithmeticKernel` runs one case per thread for the tests.

The records buffer holds draws at any word offset (`record`), and the ramps
buffer the 16 x 16 dither ranks in its first `gradientDitherWords` words, then
each draw's ramp from the record's `rampBase`: N + 2 entries of two words,
`red | green << 16` and `blue | alpha << 16`, premultiplied in 256ths of a
level. Several draws can therefore share one dispatch's buffers.

A pixel costs `GradientCost::linearPixel` (48) or `radialPixel` (128) of the
coverage kernel's fuel, and `planGradientSubmissions` splits the rectangle
into submissions of at most `CoverageLimits::submissionFuel` (2^23): 174,762
linear or 65,536 radial pixels each. `GradientRenderer` runs a draw on the
executor or the device over a canvas held on the CPU, one command buffer per
submission.

Ramps of more than `largestGradientCells` (2^22 - 1) cells, checked before
the ramp is built (a ramp takes `8 (N + 2)` bytes, at most 32 MiB), and
linear positions of 2^61 or more over the rectangle draw nothing, as on
`ColorCanvas` (`Canvas/README.md`, "Bad input").

The kernels refuse, as `unsupported`, what they cannot draw exactly:

- radial gradients whose `RadialGradientCells` are empty, which `ColorCanvas`
  draws with `RadialField::at` in doubles: a bitmap 2^15 or more on a side,
  slopes of 64 cells a pixel or more, values of 2^22 cells or more, an origin
  of 2^21 cells or more;
- halved dither columns in rows that are not contiguous;
- bitmaps wider than `ComputeCanvas::largestWidth` or above `largestPixels`.

Every index stays inside its buffer in every branch: the clip is read at
pixel 0 without a clip, the ramp entry is clamped to `0 ... N + 1`, and a
thread past the range reads the range's first pixel.

On `ComputeColorCanvas` a gradient reads the clip from its slot, at the
kernel's `clipBase`, with no readback: the pixel box comes from the clip paths
on the CPU (`Canvas::ClipExtent`), kept through `save` and `restore`. A
gradient whose
pixels cost at most `submissionFuel` joins the batch in draw order, its record
and ramp appended to the batch's buffers, while the batch has room within the
paint budget and `2^24` ramp words; a larger one flushes the batch and takes
`planGradientSubmissions` submissions of its own.

In a release build on an M4 Max (Metal), a full 1920 x 1080 canvas takes about
3 ms linear in 12 submissions and 7 ms radial in 32, against 16 ms and 43 ms
on `ColorCanvas`.

`CanvasComputeTests` checks the kernels against `eacp-canvas` on every
recording and on random paths and random colour scenes, on the executor and
the GPU;
`CanvasComputeReplay` prints a hash per scene (`Tests/Canvas/README.md`).
