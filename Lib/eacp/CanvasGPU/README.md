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
and glyphs (plain and smoothed), strokes in the stroke colour, normal, copy
and clear, `setAlpha`, clips, `save` and `restore`; its bitmap is the same for
the `rgba` and `opaque` formats.

Both canvases stroke as the CPU canvases do when the stroke is a fill: the
device-space outline of `Canvas::deviceStroke` filled with the non-zero rule.
A line at most one pixel wide, which the CPU canvases draw a segment at a time
with its coverage scaled (`DeviceStroke::contoursApart`), is not drawn:
`stroke` returns false and leaves the canvas as it was.

`Backend::device` runs the kernels on `GPU::Device::shared()` (Metal, Vulkan or
D3D12); `Backend::executor` runs the same kernels on EACP's CPU interpreter.

## What runs where

- On the CPU, in `eacp-canvas`: flattening, clipping and snapping the edges and
  stepping them into `EdgePiece`s (doubles, then 64-bit integers), and the two
  rectangle routes (`rasterizeBox`, `rasterizeFillRect`), whose coverage is
  uploaded as it is.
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

The clip follows `ClipRegion` on both canvases. While every clip is an
axis-aligned box the clip is a rect: box and `fillRect` fills are cut against
it on the CPU (`rasterizeBox` and `rasterizeFillRect` with the rect) and paint
unclipped, and any other fill is multiplied by the rect's mask rounding down.
Under any other clip a box or `fillRect` fill is multiplied rounding down and
any other fill to nearest, `(a * b + 127) / 255`. A box clip while the clip is
still a rect replaces the mask with the rect's; any other clip multiplies the
mask to nearest.

## Windows and batches

A fill's coverage can be other than zero only in its **window**: the rows that
hold pieces, and the columns from the leftmost piece to the rightmost (to the
right edge when a slab of some row winds inside right of every piece, as a row
cut by the top or bottom of the bitmap can). The kernel clears and resolves
only the window's columns and writes the window's coverage packed; a fill
paints only its window, and a clip, which also clears what lies outside it,
paints the whole canvas with zero coverage outside. A rectangle route's
coverage is cut to its nonzero box and uploaded.

Fills wait in a batch. One submission covers the rows of every fill in it,
each fill's coverage in its own words, and the paints follow in order once
every row has finished. A fill joins the batch while one submission can still
grant each of the batch's rows one unit of fuel, the batch paints at most
`submissionFuel` pixels and its rows' scratch fits `scratchWords`, up to 1024
fills; otherwise the batch is submitted first. A fill beyond one submission on
its own runs alone, its paint in submissions of at most `submissionFuel`
pixels. `getMask`, `getBitmap`, `save`, `restore` and `statistics` submit the
batch first.
Buffers grow as needed and are kept.

## Bounded submissions

No submission may run long, whatever the path: a GPU watchdog (two seconds on
Windows) removes a device whose command list runs longer. The coverage kernel
is therefore a state machine that a thread runs for a granted amount of
**fuel** and then leaves, its 32 state words in a buffer, for the next
submission to resume. Each loop iteration is one step and costs fuel by what
it does (`CoverageCost`): 1 for a plain step, 40 per 64-bit division, so a
pair of pieces that may cross costs 201 (`pairStep`, the largest step), a
pair that cannot (x extents apart, or y extents not overlapping) 2, keeping
or adding a piece to a slab 41 or 81, a flushed run 81 and each column it
crosses 41. A thread stops once its fuel is spent, so it overruns its grant
by less than one step.

The phases are those of `accumulateCoverage` with the same results: piece
ends, the pairwise crossings, a heapsort and dedup of the boundaries, then per
slab the active pieces carried over from the last slab (their x at the slab's
top found once), the pieces whose lower end is the slab's bottom added in that
order (sorted on the CPU), an insertion sort of the active crossings by (x
sum, x at the bottom, x at the top, direction, piece), and the winding walk,
whose run flushes walk their columns resumably.

For each fill, the CPU computes for every row an upper bound on its fuel from
the real loop bounds (`coverageWorkBound`: the pairs, the crossings
`coverageCrossingBound` allows, the boundaries, the pieces in every slab and
the columns of the window and of every run) and plans the submissions:

- every unfinished row gets an equal share of `CoverageLimits::submissionFuel`
  (2^23), at most `threadFuel` (2^16) and at most what its bound still allows;
- a submission holds rows only while their grants, each with one step of
  overrun, and its painted pixels, one unit each, add up to at most
  `submissionFuel`; paints join the first submission only when its grants
  cover every row's whole bound;
- each submission is one command buffer, committed and waited for, so a
  watchdog times each on its own; the kernel's count of the fuel each row
  spent comes back with its state, and the CPU checks it against the grant
  and the row's bound, throwing `std::logic_error` if either is exceeded.

On an Apple M4 Max a thread spends 2^16 fuel in about 25 ms and a full
submission takes at most about 50 ms; the limits leave a wide margin below
two seconds on slower GPUs, and `CoverageLimits` can tighten them.

`CoverageStatistics` counts the submissions, the largest grant, thread use,
submission bound and use and the longest submission, and where the time went:
edges on the CPU, planning, uploads, GPU time where the API reports it, and
state readback.

Pixel buffers hold at most `ComputeCanvas::largestPixels` (2^26) pixels, so
uploads, reads and paint dispatches stay small too.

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
them can remove the device.

Where crossings in a slab tie on all of (x sum, x at the bottom, x at the top,
direction), the kernel keeps them in piece order; `std::sort` may order them
either way. Such ties are two coincident pieces of one direction, and no scene
recorded so far differs on it.

`CanvasComputeTests` checks the kernels against `eacp-canvas` on every
recording and on random paths and random colour scenes, on the executor and
the GPU;
`CanvasComputeReplay` prints a hash per scene (`Tests/Canvas/README.md`).
