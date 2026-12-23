# CanvasGPU

`eacp-canvas-gpu` (`eacp::CanvasGPU`) draws what `Canvas::AlphaCanvas` draws,
byte for byte, with the coverage of the general route and every blend run as
EACP compute kernels in 32-bit integers. It is a separate target so that
`eacp-canvas` keeps depending on `eacp-core` alone; it is built where
`EACP_HAS_GPU` is on.

```cpp
auto canvas = CanvasGPU::ComputeCanvas {width, height, CanvasGPU::Backend::device};
canvas.fill(path, Canvas::FillRule::evenOdd);
auto mask = canvas.getMask();
```

`Backend::device` runs the kernels on `GPU::Device::shared()` (Metal, Vulkan or
D3D12); `Backend::executor` runs the same kernels on EACP's CPU interpreter.

## What runs where

- On the CPU, in `eacp-canvas`: flattening, clipping and snapping the edges and
  stepping them into `EdgePiece`s (doubles, then 64-bit integers), and the two
  rectangle routes (`rasterizeBox`, `rasterizeFillRect`), whose coverage is
  uploaded as it is.
- `CoverageKernel`, one thread per pixel row: `accumulateCoverage` of
  `Coverage.cpp`, step for step: the slab boundaries (every piece end and every
  crossing of two pieces), the crossings of each slab sorted by the same keys,
  the runs where the winding changes between inside and outside, their column
  crossings, and cover and area per column, then `min(floor(256 * area), 255)`.
- `PaintKernel`, one thread per pixel: the clip multiplied in,
  `(a * b + 127) / 255`, and the fill landed source-over,
  `src + dst * (255 - src) / 255`, on a canvas of one `uint` per pixel.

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
- `roundDiv(n, d)` takes the divisor as a 32-bit magnitude and a sign, negates
  the numerator for a negative divisor as `FixedPoint::roundDiv` does, divides
  the magnitude by restoring division over the 32 low bits with the high word
  as the starting remainder (the remainder's 33rd bit carried, so any divisor
  below 2^32 works), turns the truncated quotient into the floored one for a
  negative numerator, and adds one when `remainder >= divisor - remainder`,
  which is `floor((2n + d) / 2d)` without forming `2d`;
- the value's top bits are the high word shifted arithmetically.

The division needs the quotient to fit 32 bits (the high word below the
divisor): every quotient above is a coordinate of the result, at most the
bitmap's width in 2^-20 pixel. That and the `Int` coordinates give the bounds:

- Width at most 2046 pixels (`ComputeCanvas::maxWidth`): x on the 2^-20 grid,
  and the next pixel boundary past it, stay below 2^31; a crossing divisor
  `|dLo| + |dHi|` stays below 2^32; two x summed for the sort key stay below
  2^32 as a `uint`.
- Height: any; each row works within its own 2^20 units of height, and a
  piece's y in 1/4096 pixel must fit an `Int` (below 2^19 rows).
- Coordinates: any; `eacp-canvas` clips edges to the bitmap before they reach
  the kernel.
- Per row, cover sums of up to 2^11 full-height boundaries; the area of a
  column, at most 2^41 per boundary, is kept in 64 bits.

## Limits

One thread walks a whole row, the slab boundaries are found pairwise and the
sorts are insertion sorts, so a row of n pieces costs O(n^2) xAt divisions of
32 steps each, and scratch of `2n + n(n - 1) / 2 + 8n + 3 (width + 1)` words.
Correct first: rows with hundreds of pieces are slow, and the kernel has none
of a production rasterizer's tiling. A fill whose slowest row takes longer than
Windows' two-second GPU watchdog removes the D3D12 device; a random path of
curves across a 1802 x 26 bitmap, 8.9 s in three fills on an M4 Max, is over
that limit.

Every scratch index must stay inside the row's own words, even in a branch
whose value is discarded (both operands of `||` are evaluated): D3D12 binds
the buffers as root descriptors, with no bounds check, and a read outside
them can remove the device.

Where crossings in a slab tie on all of (x sum, x at the bottom, x at the top,
direction), the kernel keeps them in piece order; `std::sort` may order them
either way. Such ties are two coincident pieces of one direction, and no scene
recorded so far differs on it.

`CanvasComputeTests` checks the kernels against `eacp-canvas` on every
recording and on random paths, on the executor and the GPU;
`CanvasComputeReplay` prints a hash per scene (`Tests/Canvas/README.md`).
