# Canvas

`eacp-canvas` (`eacp::Canvas`) fills paths into 8-bit coverage on the CPU, pixel
for pixel the way CoreGraphics fills them into an alpha-only bitmap. It
depends on `eacp-core` alone.

```cpp
auto path = Canvas::Path {};
path.addEllipse({2.5, 2.5, 20, 20});

auto canvas = Canvas::AlphaCanvas {32, 32};
canvas.fill(path, Canvas::FillRule::evenOdd);
const auto& mask = canvas.getMask();
```

## Conventions

- Coordinates are pixels with CoreGraphics' orientation: the origin at the
  bitmap's bottom-left corner, y up. Pixel `(x, r)` covers
  `[x, x + 1] x [r, r + 1]`.
- A `Mask` stores its rows from the top, as a bitmap in memory does:
  `mask.at(x, rowFromTop)`.
- Coverage is opaque: a pixel fully inside is 255.

## Pieces

| Header | What it does |
| --- | --- |
| `Path.h` | `Path`: move, line, quad, cubic, close; rect, ellipse and rounded rect in CoreGraphics' element order. `Point`, `Rect`, `FillRule`. |
| `Flatten.h` | `flatten(path)`: closed `Polygon`s in doubles. |
| `Edges.h` | `buildEdgePieces(polygons, w, h)`: every edge clipped, snapped to 1/4096 pixel and stepped into `EdgePiece`s, each inside one pixel row. Integer from here on. |
| `Coverage.h` | `accumulateCoverage(pieces, rule)`: the area inside the fill in each pixel. |
| `RectRaster.h` | `findAxisAlignedBox`, `rasterizeBox`, `rasterizeFillRect`: the rectangle routes; `coverageOfBox`, `coverageOfFillRect`: the same as one coverage per column and per row, multiplied across by `crossedCoverage`. |
| `Rasterizer.h` | `rasterize(path or polygons, rule, w, h)`: picks the route. |
| `ParallelRasterizer.h` | `ParallelRasterizer`: many masks at once across cores, with the same pixels as `rasterize` and `strokeCoverage`. |
| `Mask.h` | `Mask`, `multiply` (clip), `compositeOver` (one fill over another). |
| `Clip.h` | `ClipRegion`: the clips so far, and fills' coverage through them. |
| `ClipBounds.h` | `ClipExtent`, `pixelsOfRect`, `pixelsOfOutline`: the box of the pixels a clip touches, where a gradient's dither tile starts. |
| `Color.h` | `Rgba8`, `premultiply` (an sRGB colour to bytes), `blend` (one pixel), `BlendMode`, `BitmapAlpha`, `ColorBitmap`. |
| `ColorCanvas.h` | `setFillColor`, `setStrokeColor`, `setAlpha`, `setBlendMode`, `fill`, `fillRect`, `fillGlyph`, `stroke`, `drawLinearGradient`, `drawRadialGradient`, `setShadow`, `clip`, `save`/`restore` on an RGBA bitmap. |
| `Image.h` | `ImageSampler`, an image resampled over a rectangle a row at a time. |
| `TransformedImage.h` | `TransformedImageSampler`, the same for an image rotated, sheared, mirrored or turned by quarters, and `TransformedImageGrid`, which samples it takes. |
| `ImagePosition.h` | The fixed-point positions both samplers step, and how neighbouring samples mix. |
| `ImageReduction.h` | `ImageView`, `Interpolation`; `AxisReduction` (the weights that average an axis down), `ImageRows` (an image's premultiplied rows, reduced for medium and high). |
| `Shadow.h` | `Shadow`, `shadowWeights`, `castShadow`: a shape's coverage blurred and moved. |
| `Gradient.h` | `GradientStop`, `GradientExtent`; `GradientRamp` (a gradient's colours per cell), `dither`, `LinearField`, `RadialField`, `LinearGradientCells` and `RadialGradientCells`: the pieces of CoreGraphics' gradient shading. |
| `Glyph.h` | `rasterizeGlyph(outline, style, pen, w, h)`: a glyph from its outline, as CoreText draws it with subpixel positioning, plain or with font smoothing. `GlyphStyle`. |
| `Stroke.h` | `StrokeStyle` (width, `LineCap`, `LineJoin`, miter limit, dashes); `strokeOutline` and `dashPath`, as `CGPathCreateCopyByStrokingPath` and `CGPathCreateCopyByDashingPath` build them; `deviceStroke` and `strokeCoverage`, a stroke as `CGContextStrokePath` draws it. |
| `Hairline.h` | `hairlineStroke(lines, width, capExtension, w, h)` and `hairlineCoverage(stroke, w, h)`: polylines at most one pixel wide, stepped a pixel column at a time as `CGContextStrokePath` draws them, set up in floating point and drawn with 32-bit integers. |
| `AlphaCanvas.h` | `fill`, `fillRect`, `fillGlyph`, `stroke`, `clip`, `save`/`restore` on one mask. |

## The rules

- Flattening: quads are raised to cubics; a cubic is halved at t = 1/2 until
  the largest of `|P0 - 2 P1 + P2|` and `|P1 - 2 P2 + P3|`, per axis, is at
  most 1/15 pixel, 16 halvings at most.
- Edges are clipped to the bitmap in doubles before snapping: cut at y = 0
  and y = height; a part left of x = 0 moves onto x = 0, a part right of the
  bitmap onto x = width, both still counting towards the winding.
- Vertices snap to `floor(v * 4096 + 0.5)`.
- Each edge is stepped from its lower end along its major axis
  (`|dy| >= |dx|` is steep) with a slope of 12 fractional bits,
  `trunc(dMinor * 4096 / |dMajor|)`, the minor coordinate at a major
  boundary `start + floor(slope * distance / 4096)`. A steep edge ends at its
  stepped x; a shallow one at its true end, unless it was cut at the top.
  Crossings of the minor axis's pixel boundaries come from the inverse slope,
  stepped from the same start and kept inside their step.
- A shallow edge whose slope truncates to zero becomes two horizontal halves
  joined by a vertical step at its middle x; a steep one, two vertical halves.
- Per row, the pieces are cut where they end or cross, and only the pieces
  where the winding changes between inside and outside count, so overlapping
  contours add no coverage under the non-zero rule.
- A pixel's value is `min(floor(256 * area), 255)`, with no rounding
  allowance: the area is summed in integers on a grid of 1/2^20 pixel, where
  the pieces' crossings with each other and with pixel columns are rounded to
  the nearest grid point, and an area that lands exactly on a multiple of
  1/256 keeps that value.
- Between two such cuts the pieces go from left to right by the sum of their x
  at the two cuts, then x at the lower one, then falling before rising, then
  by their order in the row, as the compute kernel orders them; the order of
  tied pieces changes the bytes, so it is fixed rather than left to
  `std::sort`. `Coverage.cpp` sweeps the row upwards keeping that order. Two neighbours at
  least two grid units apart both here and where the first of them ends cannot
  swap or tie in between, so they are not compared again: a cut only looks at
  the places where pieces start or end and at neighbours closer than that.
- A path of one four-corner contour of lines whose sides, snapped, run
  horizontal and vertical (a vertical side may lean less than 1 in 4096)
  fills its bounds by the box route: per axis and pixel an 8-bit length,
  `floor(low / 16)` off the bottom and `ceil(high / 16) - 1` at the top, the
  two multiplied and divided by 255, rounding down. A side ending at 254 in a
  pixel its other edge fills reads 255 when the other axis is full.
- `fillRect` snaps to 1/256 pixel, takes one unit off each axis's covered
  length and multiplies the two, divided by 255.
- Clips multiply in order, `(a * b + 127) / 255`; each fill lands
  source-over, `src + dst * (255 - src) / 255`. Fills meet the clip through
  `ClipRegion`, which `AlphaCanvas` and `ColorCanvas` both use, by the next
  two rules.
- While every clip is an axis-aligned box, the clip is a rect: the boxes'
  intersection in doubles, snapped to 1/256 pixel as `fillRect` snaps. A box
  or `fillRect` fill inside it takes, per axis and pixel, the 8-bit coverage
  of each lower side (255 minus its offset into the pixel, 255 where no side
  falls in the pixel) and of each upper side, multiplies the fill's and the
  clip's lower sides and their upper sides (each `a * b / 255`, rounding
  down), adds the two less 255, and multiplies the axes across. Any other fill
  is multiplied by the clip rect's `fillRect` coverage, rounding down.
- A box or `fillRect` fill under any other clip is multiplied by the clip
  mask rounding down, any other fill to nearest.

## Strokes

`stroke(path, style, transform)` outlines the path in its own space, maps
the outline through the transform and fills it with the non-zero rule, as
CoreGraphics strokes wider lines. The outline is the one
`CGPathCreateCopyByStrokingPath` returns, element for element for lines:

- An open subpath is one contour: the left side forward, the end cap, the
  right side backward, the start cap. A closed one is two: the left side with
  the closing join, then the right side, from the start point.
- Each segment emits its offset end point. The inner side of a join is a
  line to the next offset start, through the vertex when either segment is
  shorter than half the width. The outer side is a miter while
  `limit^2 (1 + cos turn) >= 2`, else a bevel; a round join is one cubic
  arc, `4/3 tan(angle / 4)` long, the tangent taken from the half angle's
  sine and cosine by square roots rather than from `atan2` and `tan`. With
  `s = width * sin(turn / 2)`, a join with `s < 0.1` emits nothing and one
  with `s < sqrt(0.05)` is a bevel. A turn of 180 degrees is a round arc on
  the second side only.
- Caps: butt, square (half the width on), round (two quarter arcs). A
  subpath of no length draws a dot facing `(1, 1) / sqrt(2)`, or the
  direction of a segment shorter than 1e-4, which is dropped; butt dots draw
  nothing, and a width of 0 draws nothing.
- Curves are cut where `x''` or `y''` is 0, then each piece is offset by a
  cubic through the offset ends and the offset middle, halved until the
  offset at t = 1/4 and 3/4 is within 0.1 pixel. CoreGraphics' own pieces
  differ by up to a few tenths of a pixel, more at cusps.
- Dashes restart each subpath, continue around corners, and do not join across
  a closed subpath's start. An odd pattern repeats; the phase wraps. A dash
  of no length is a segment 1/65536 long, and a dash ending on a segment's
  end carries such a piece into the next. Curves are measured along a
  polyline halved until its second differences are within 0.3625 pixel, and
  cut by de Casteljau. Dashes whose lengths add up to less than a pixel
  along the line are a solid line, as are more than 2^16 dashes and gaps
  along the path ("Bad input").

A line at most one pixel wide under a rotation, reflection or uniform scale
is drawn by `hairlineStroke` and `hairlineCoverage` (`Hairline.h`), after
dashing, in device space, without joins:

- A stroke that is one horizontal or vertical segment covers the exact area
  `a` of its rectangle of the device width, lengthened by half the width at
  each end for square and round caps, as `ceil(256 a) - 1`.
- Any other segment steps along its major axis, y when `|dy| = |dx|`, a pixel
  column (row) at a time. Column `c` holds `P(row) = floor(256 * area)` of a
  band of thickness `sqrt(1 + slope^2)`, centred on the line at the column's
  centre; a level segment inside a longer path puts `floor(256 a) + 1` in the
  row holding its upper edge and the rest of 256 in the row below. A whole
  column's value is `floor(P * width)`; the columns the segment ends in take
  `floor(P * share * width)` of the share of the column the segment covers.
- Where whole columns of several segments meet, the largest counts in full
  and each other a quarter; the end columns of segments add. The total is
  clamped to 255. Separate strokes are composited one over the other.
- Curve segments are one-pixel butt-ended outlines filled one at a time,
  their coverage added, clamped and multiplied by the width, and added to
  the lines'.

`hairlineStroke` does all the floating point, once per stroke, with basic
operations and `sqrt` only, so it gives the same result on every compiler;
so do dashing and the curves' one-pixel outlines before it, which measure
lengths with `sqrt` and use no trigonometry; neither do the round joins and
caps of wider strokes.
It describes each segment by integers: stepping axis, columns, the centre in
the first column and its step per column in fixed point with 24 fractional
bits, slope and half thickness, and the values of its two end columns. A
stroke adds a table of `floor(v * width)` for `v` from 0 to 256, used for
whole columns and for curves, and a rectangle the values of its corner, edge
and inner pixels. `hairlineCoverage` then works per pixel with 32-bit integer
operations alone, so the same values can be computed on a GPU: the column's
centre from 12-bit halves of the step, the band's area from the slope by long
division a few bits at a time, and the combination of columns with shifts.
The column's centre alone is taken in 64 bits here, exact for any number of
columns; `eacp-canvas-gpu` keeps it in 32 bits from 12-bit halves of the step
and of the first centre, exact up to `ComputeCanvas::largestWidth` columns,
its widest and tallest bitmap, so the two agree on every bitmap both draw.

The column profile is a level or two off CoreGraphics' near the peak and in
the tails; joins between an x-stepped and a y-stepped segment, the start of a
segment that ends in its first column, and thin curves differ by more.

Compared with filling each segment's one-pixel outline and scaling it by the
width, this route has fewer differing pixels in every thin-line group with
straight segments; `p1/curve/thin`, curves only, is unchanged. Three worst
differences are larger, and their test limits are raised:
`referenceWidth` (`stroke/width`) from 41 to 43, at the first row of a
near-diagonal y-stepped segment; `heldOutThin` (`hs/thin`) from 90 to 103, at
a join between an x-stepped and a y-stepped segment; `heldOutTransform`
(`hs/ctm`) from 74 to 84, where a thin curve crosses a line.

## Colour

`ColorCanvas` draws solid fills into 8-bit premultiplied RGBA in sRGB, as a
CGBitmapContext with `kCGImageAlphaPremultipliedLast` does, and with
`BitmapAlpha::ignored` as one with `kCGImageAlphaNoneSkipLast` does, its fourth
byte included. In normal, copy and clear the two bitmaps come out the same.
Coverage and clips are as above, glyphs included; a glyph's smoothing level
comes from the fill colour.

- The colour converts once per fill, in 32-bit floats: each part and the alpha
  (times `setAlpha`'s, in doubles) clamped to 0 to 1, then `A = a * 255`, and
  each channel `(int) (c * A + 0.5f)`, the alpha as `c = 1`. Nothing else is in
  floating point.
- Normal (source-over) with a source alpha byte below 255, at coverage `m`:
  `s' = (s * m + 127) / 255` for every channel, the alpha too, then
  `s' + (d * (255 - a') + 127) / 255`, `a'` the scaled alpha.
- Normal with an opaque source, and copy with any source:
  `(((s * m * 257) >> 8) + ((d * (255 - m) * 257) >> 8) + 2) >> 8`.
- Clear: `(d * (255 - m) + 127) / 255`.
- The Porter-Duff and plus modes, with `q(a, b) = (a * b + 127) / 255`,
  `mix(a, b, c, e) = (a * b + c * e + 127) / 255` rounded once, `s' = q(s, m)`,
  and `sa`, `sa'` and `da` the alphas of `s`, `s'` and the destination:

  | `BlendMode` (`CGBlendMode`) | Each channel |
  |---|---|
  | `sourceIn` (18) | `q(s, q(da, m)) + q(d, 255 - m)` |
  | `sourceOut` (19) | `q(s, q(255 - da, m)) + q(d, 255 - m)` |
  | `sourceAtop` (20) | `mix(s', da, d, 255 - sa')`; `sourceIn` when `sa` is 255 |
  | `destinationOver` (21) | `mix(s', 255 - da, d, 255)` |
  | `destinationIn` (22) | `q(d, sa' + 255 - m)` |
  | `destinationOut` (23) | `q(d, 255 - sa')` |
  | `destinationAtop` (24) | `mix(s', 255 - da, d, sa' + 255 - m)` |
  | `exclusiveOr` (25) | `mix(s', 255 - da, d, 255 - sa')`; `sourceOut` when `sa` is 255 |
  | `plusDarker` (26) | alpha `A = min(sa' + da, 255)`, colours `max(A - (sa' - s') - (da - d), 0)` |
  | `plusLighter` (27) | `min(s' + d, 255)` |

- The separable modes, for opaque and translucent sources alike, with `s'`,
  `sa'`, `d` and `da` as above, `/` dropping the fraction: the alpha is
  `A = sa' + da - q(sa', da)`, each colour
  `(max(s' * (255 - da) + d * (255 - sa') + B, 0) + 127) / 255`, at most 255.
  A pixel with `sa'` 0 keeps its bytes. In `B`, `s` and `sa` stand for `s'`
  and `sa'`:

  | `BlendMode` (`CGBlendMode`) | `B` |
  |---|---|
  | `multiply` (1) | `s * d` |
  | `screen` (2) | `s * da + d * sa - s * d` |
  | `overlay` (3) | `2 * s * d` when `2 * d <= da`, else `sa * da - 2 * (da - d) * (sa - s)` |
  | `darken` (4) | `min(s * da, d * sa)` |
  | `lighten` (5) | `max(s * da, d * sa)` |
  | `colorDodge` (6) | 0 when `d` is 0, else `d * sa * sa / (sa - s)`; the colour is at most `A`, and is `A` when `s >= sa` |
  | `colorBurn` (7) | `sa * da` when `d >= da`, else `sa * da - (da - d) * sa * sa / s`; the colour is 0 when `s` is 0 |
  | `softLight` (8) | `d * sa + w`, `w` being `(2 * s - sa) * d * (da - d) / da` rounded away from 0 |
  | `hardLight` (9) | `2 * s * d` when `2 * s <= sa + 1`, else as `overlay` |
  | `difference` (10) | `abs(s * da - d * sa)` |
  | `exclusion` (11) | `s * da + d * sa - 2 * s * d` |

  Dodge and burn's `B` is not held to 0 to `sa * da`, so with translucent
  colours they go further than the PDF formulas. A `hardLight` colour can be
  one above its alpha.
- The HSL modes, with `s'`, `sa'` and `da` as above and `d` held to at most
  `da`: the alpha is `A` as above, and each colour is
  `mix(s', 255 - da, d, 255 - sa') + C`. `C` is worked out from all three
  channels of `S = q(s', da)` and `D = q(d, sa')`, within the limit
  `T = q(sa', da)`:

  | `BlendMode` (`CGBlendMode`) | `C` |
  |---|---|
  | `hue` (12) | `setLum(setSat(S, sat(D)), D)` |
  | `saturation` (13) | `setLum(setSat(D, sat(S)), D)` |
  | `color` (14) | `setLum(S, D)` |
  | `luminosity` (15) | `setLum(D, S)` |

  - `lum(c) = (77 * r + 151 * g + 28 * b + 128) >> 8`, and `sat(c)` is the
    highest channel less the lowest.
  - `ratio(v, n, m) = (v * ((n << 16) / m) + 32768) >> 16`.
  - `setSat(c, w)` is `ratio(c - lowest, w, sat(c))` in each channel, 0 when
    `sat(c)` is 0.
  - `setLum(c, e)` adds `lum(e - c)` to each channel. With `l` the `lum` of
    the result: if its lowest channel is below 0, each becomes
    `l + ratio(c - l, l, l - lowest)`; if its highest is above `T`, each
    becomes `l + ratio(c - l, T - l, highest - l)`.

  `l` can round to one above `T`. Then a channel can end above the limit, and
  where the sum passes 255 it keeps its low 8 bits, as CoreGraphics' does: in
  `color`, an opaque (255, 255, 159) over white gives (255, 255, 9).
- With `BitmapAlpha::ignored` the separable and HSL modes take `da` as 255 and
  write 255 to the fourth byte. A Porter-Duff or plus mode that reads `da`
  becomes the one it equals over an opaque destination, applied to the fourth byte too: `sourceIn` copy,
  `sourceOut` clear, `sourceAtop` normal, `destinationAtop` `destinationIn`,
  `exclusiveOr` `destinationOut`; `destinationOver` changes nothing, and
  `plusDarker` takes `da` as 255.
- In every mode a pixel of zero coverage keeps its bytes: `copy`, `sourceIn`,
  `destinationIn` and the like clear nothing outside the shape or the clip.
- No product exceeds 2^25, so every step fits a 32-bit integer.
  Results do not depend on a fill's size or position.

## Gradients

`drawLinearGradient(stops, start, end, extent, transform)` and
`drawRadialGradient(stops, startCentre, startRadius, endCentre, endRadius,
extent, transform)` draw as `CGContextDrawLinearGradient` and
`CGContextDrawRadialGradient` do with a `CGGradient` of sRGB stops, `extent`
standing for the drawing options and `transform` for the CTM. A gradient
covers the clip, with no antialiasing of its own.

- Stops sort by location, stably. A location outside 0 to 1, or no stops,
  draws nothing. Each part clamps to 0 to 1.
- The ramp: `L` pixels long, the gradient has `N = 16 * ceil((L + 2) / 16) - 2`
  cells. Cell `k` holds the colour at `t = (k + 0.5) / N`, with the colours at
  t = 0 and t = 1 either side. Colours mix between stops unpremultiplied in
  32-bit floats, then each channel is `(int) (c * a * 65280 + 0.5f)` and the
  alpha `(int) (a * 65280 + 0.5f)`: 8-bit levels with 8 bits of fraction.
- The colour at t = 0 is the last stop at location 0 or below, else the
  first stop; the colour at t = 1 is the last stop.
- A pixel centre with t from 0 up to below 1 takes cell
  `ceil(t * N - t / 256) - 1`: `t * N` less `1 / 256` of t, and t = 0 exactly
  takes the colour at t = 0. Below 0 or from 1 up (t itself, not the lessened
  value), it takes the end colours where `extent` allows, else nothing is
  drawn there.
- Linear: `t` is the position along start to end in user space, and `L` the
  length of start to end in the bitmap, `|M (end - start)|` for the CTM's
  linear part `M`. A start equal to the end runs one unit along user x.
  `t * N` is stepped across the bitmap in 64-bit fixed point with 32
  fractional bits, a tie within 2^-20 of a cell boundary going to the lower
  cell; the cell is taken from `p - p / (256 N)`, the quotient truncated.
- Radial: `t` is the largest root whose circle passes through the pixel centre
  with a radius of at least 0 and which `extent` allows. `L = (|c1 - c0| +
  |r1 - r0|) |M u|`, `u` the unit vector from `c0` to `c1`, or `(1, 0)` when
  the centres meet. Equal circles give every pixel t = +inf or -inf.
- The radial root is found in integers (`RadialGradientCells`), so that a
  machine with 32-bit integer arithmetic alone finds the same cells. With
  `u = p - c0` in user space, `b = u . (c1 - c0) + r0 (r1 - r0)`,
  `w = (r1 - r0) u + r0 (c1 - c0)`, `s = u x (c1 - c0)` and
  `a = |c1 - c0|^2 - (r1 - r0)^2`, the roots are `t = (b +- sqrt(|w|^2 -
  s^2)) / a`. Scaled by `N / a` (`|N / a|` for `w` and `s`), `b`, `w` and `s`
  are affine in the pixel's column and row: coefficients in 64-bit fixed point
  with 40 fractional bits, rounded to 24 fractional bits per pixel. The sum of
  squares takes 96 bits and its square root, rounded to nearest, 48 bits.
  Circles touching inside (`a = 0`) take `t N = (|w|^2 - s^2) / b` with
  `w = u`, `s = r0` scaled by `N / (|c1 - c0| + |r1 - r0|)` and `b` by twice
  that squared over `N`, a 96-bit by 48-bit quotient. Bitmaps of 2^15 pixels
  or more on a side, slopes of 64 cells a pixel or more, or values of 2^22
  cells or more anywhere in the bitmap fall back to the root in doubles. The
  cell of a root `p` (24 fractional bits) is taken from `p - p / (256 N)` as
  for linear gradients.
- Dither: a channel `v` becomes `(v + 255 - r) >> 8`, `r` from a fixed 16 x 16
  table (a permutation of 0 to 255) at the pixel's column and row, counted from
  the top, from a tile origin. The column is `x` itself, except where t is
  constant along rows of a linear gradient, `(x >> 2) + {0, 1, 1, 2}[x & 3]`;
  for a radial gradient from a point at the centre of its end circle under a
  CTM with `b = 0`, `(x + 1) >> 1`, and the linear one in rows whose centre
  passes above or below the end circle and when both circles are one point.
- The tile origin is the top-left corner of the clip's pixel box,
  `floor(left + 1/256)` and `ceil(top - 1/256)` in the bitmap's
  y-up space. With neither extent set the box is cut down first to a box
  around a rectangle in user space: for a linear gradient, from start to end
  along the axis and across it as far as the clip box's corners reach. For
  a radial one, along the line of centres (along x when they meet), around the
  larger circle when one holds the other and from `-r0` to `d + r1`
  otherwise, `max(r0, r1)` either side, each range cut down to the reach of
  the clip box's corners along and across that line.
- The clip's pixel box (`getClipPixelBox`, `ClipBounds.h`) comes from the clip
  paths, not their coverage: a sliver too thin to cover a pixel still counts.
  It starts as the bitmap cut to every box clip, in whichever order they were
  set, sides snapped to 1/256 pixel. Each path clip then cuts it, in order, to
  the whole pixels around the path's part inside the box so far, that part's
  points snapped to 1/4096 pixel. Contours are cut to the box's rows, then its
  sides: each stretch of a contour between those rows counts its first point,
  moved onto the nearer side when it lies outside, and an edge wholly past a
  side counts no more than that. A contour left with a single point, or level
  all along, counts nothing. A gradient draws nothing outside the box, whatever
  the clip's coverage there.
- The dithered colour is faded by the global alpha byte (`setAlpha`, converted
  as a colour's alpha) as `(s * A + 127) / 255` on every channel. Normal: faded
  again by the clip coverage the same way, then source-over at full coverage.
  Copy: `(s * m + d * (255 - m) + 127) / 255`. The other modes: as for fills,
  except `sourceIn` `mix(s, q(da, m), d, 255 - m)`, `sourceOut`
  `mix(s, q(255 - da, m), d, 255 - m)`, `destinationOver`
  `mix(s, q(255 - da, m), d, 255)`, and `sourceAtop` and `exclusiveOr`, which
  take the first form for every source.
- Everything per pixel is integer, apart from the fallback above. Lengths and
  coefficients are set up in doubles with correctly rounded steps only (no
  `hypot`), and `eacp-canvas` builds without floating-point contraction in
  every configuration.
- The set-up is in `planLinearGradient` and `planRadialGradient` (`Gradient.h`):
  ramp, cells and tile origin from the clip's pixel box. `eacp-canvas-gpu`'s
  gradient kernels start from the same plans and pixel box (`ClipExtent`).

Known differences:

- Exact ends: at pixel centres at exactly t = 0 or t = 1 of an end not
  extended, CoreGraphics draws or leaves out the pixel depending on the
  direction of the axis: drawn at t = 0 and left out at t = 1 for an axis
  pointing along +x, the reverse along -x, and both left out for some starts
  at a fraction of a pixel. `eacp-canvas` draws t = 0 and leaves out t = 1.
- Long ramps of several stops: at 510 cells or more, CoreGraphics picks a
  neighbouring cell on up to a few percent of pixels near whole numbers, as if
  `t * N` were off by up to about 0.0014 cells at 510 (largest mid-ramp) and
  by about 0.007 t at 1022.
- Whole starts: some unextended linear gradients starting just short of a
  whole pixel are a level off along whole columns.
- Single pixels where `t * N - t / 256` lies very close to a whole number take
  the neighbouring cell, which at t = 0 and t = 1 decides whether the pixel is
  drawn.
- Path clips carry their coverage differences into the gradient. Under a few
  nested path clips (6 of 2014 random ones) the dither differs by a level over
  much of the gradient.

## Transparency layers

`ColorCanvas::beginLayer()` starts a transparent bitmap that drawing goes to
until `endLayer()` composites it as one image. `beginLayer(rect)` limits the
layer to `rect`, grown to whole pixels. `getBitmap()` leaves out layers still
open.

- `beginLayer` saves the state, then sets alpha 1, `BlendMode::normal` and no
  clip. Colours, stroke style and the CTM carry over. `endLayer` restores once
  and composites with the alpha, mode and clip it then finds, so an unbalanced
  `save` or `restore` inside changes how the layer lands. With no layer open
  it is a `restore`.
- The layer's box is the clip's pixel box within the rect, and holds nothing
  when box clips share no area at 1/256 pixel. The outer clip's coverage
  applies once, when compositing. Clips set inside apply inside.
- Edges are rasterized within the layer's box, and a gradient's dither tile
  starts at its corner.
- A layer always has alpha, also over `BitmapAlpha::ignored`.
- Transparent pixels count: `copy`, `clear`, `sourceIn`, `sourceOut`,
  `destinationIn` and `destinationAtop` change the destination over the whole
  box, wherever the clip covers it.
- Below alpha 1 a layer composites as a shading does. At alpha 1 the separable
  and some Porter-Duff modes round differently (`blendLayer`), and
  `destinationAtop`, and the fourth byte with `BitmapAlpha::ignored`, depend
  on whether the clip has partial pixels (`ClipEdges`).

Known differences from CoreGraphics:

- A rectangle clip drawn as a path with an extra point on a side can count as
  having partial pixels where CoreGraphics' does not.
- Where a path clip ends within a fraction of a hundredth of a pixel of
  another clip's side, the layer's box can hold a row or column that
  CoreGraphics' does not (118 of 20,000 clips made to nearly touch, landed
  with the clips off).

## Shadows

`ColorCanvas::setShadow(offset, blur, r, g, b, a)` gives every fill, stroke,
glyph, gradient, layer and image a shadow until `clearShadow()`, as
`CGContextSetShadowWithColor` does. It is saved state, and `beginLayer` starts
without one.

- The shadow is painted first, as a solid fill in the current mode through its
  blurred coverage and the clip; the shape is painted over it. Its alpha is
  the shadow's times the fill's (or stroke's) times the global one, and below
  1/255 it is left out.
- In `clear` mode a fill's shadow is cast by the shadow's alpha alone. Strokes
  and glyphs keep the rule above.
- The offset moves by whole pixels, halves away from zero, y up. The CTM does
  not apply to it.
- The blur's radius is `ceil(blur)`, or 0 below 0.5. Its weights are
  `floor(16384 k / sum)` with `k = exp(-2 (i / r)^2)`, applied to rows and then
  to columns, each rounded to 8 bits as `(sum + 8192) >> 14`.
- The shape is rasterized in the clip's pixel box grown on each side by the
  rounded offset, the rounded blur and one pixel, so parts outside the bitmap
  cast. Above 2^26 pixels the shadow uses only the pixels that can reach the
  clip, and the shape its ordinary route.
- Left of and below the origin, coordinates snap towards it: a path's to
  1/4096 pixel, a `fillRect`'s to 1/256.
- Under a rect clip with a side between pixels, a box that starts in an earlier
  pixel than the clip and ends no later than it takes the clip's own coverage
  in its last column or row.

A layer casts as one image, when it ends:

- The shadow comes from the layer's alpha bytes and the shadow, global alpha,
  mode and clip `endLayer` finds, in every mode, `clear` too. The layer is then
  painted over it as it would be without one.
- The layer's box is the clip's pixel box grown as a shape's is, by the shadow in
  force at `beginLayer`. The rect of `beginLayer(rect)` grows the same way, so
  what lies between it and the grown rect shows as well as casts. The box may
  reach past the bitmap and an outer layer.
- A shadow whose own alpha is below 1/255 neither casts nor grows a layer.
- When the grown box would need masks above 2^26 pixels the layer keeps to the
  clip, and only what lies there casts.

A gradient casts by the alpha byte of its dithered colours, before the clip and
the global alpha:

- They are taken over the clip's pixel box, grown as above, within the bitmap or
  open layer. Under a path clip the shadow fills the whole clip.
- The dither tile starts at the grown box's corner, also when that is outside the
  bitmap, for the gradient's own pixels too. Where the tile's columns are halved
  or quartered (radial gradients from a point about their centre, and constant
  rows) the halving counts from the first column drawn: the grown box's within
  the bitmap for the shadow, the clip's for the gradient itself.

An upright image casts as a layer does, `clear` included, and is then painted over
its shadow as it would be without one, but for the rows cropped away: under a shadow
of alpha 1/255 or more, whatever the global alpha, they are those outside the clip's
pixel box grown as a shape's is, not cut to the bitmap. A row next to the clip is then
still there to mix in. `ImageCaster` gives the alpha it casts by, which is not always
the alpha it draws:

- The image is sampled again over its own pixels within the clip's pixel box, grown
  as a shape's is; above 2^26 of them, within the clip's box. `medium` and `high`
  first reduce the whole image, colours too, as when it is drawn.
- At whole pixels and unscaled, also after reducing, it is the alpha byte. The rules
  below are those of [Images](#images) but for what they say.
- Positions step from the first of those pixels, and the rectangle's offset is taken
  from there before it is rounded to a float. Rows are cropped away as from the image
  drawn over the shadow. What the top edge falls short by, `h * (h * (1 / h))`, is
  added to that offset.
- A pixel has `X * Y >> 22` of coverage, `X = floor(32768 * x)`. The alpha times it,
  over 255, is rounded down.
- `Y` is 32767 for a whole row and `ceil(32768 * y) - 1` for a cut one, `y` measured in
  32.32 samples. With `s` the float scale, `a` its inverse and `o` the float offset, row
  `k` is at `c = trunc((0.5 * a - o * a) * 2^32) + k * step`, `step = floor(a * 2^32)`.
  Cut at the top, `y = (c + (step >> 1)) * s / 2^32`; at the bottom of `n` samples,
  `y = (n * 2^32 - (c - (step >> 1))) * s / 2^32`; at both, their sum less 1.
- Where a side of the rectangle cuts through one of those pixels, an axis takes the
  nearest sample when reduced 4 times or more, and leaves out the share of 1/16
  when a pixel steps a whole number of samples. The last sample of the rows kept
  counts as its premultiplied red, but not as the neighbour of the one before it on a row
  that mixes in no other.
- Where none does, both axes take the nearest sample when each steps by exactly 1 or
  by 4 or more, and one by 4 or more. The share of 1/16 is kept. The first pixel
  mixes in no neighbour when the offset puts it short of its centre, nor does one
  past an end, which still takes its own sample. The last sample counts as the one
  before it in the row, and as clear in an image of one column and more rows.

An image under any other transform casts the same way, and is then painted as without a
shadow. `TransformedImageCaster` samples it again over the same box by the rules of
[Images](#images) for such transforms but for these:

- The pixels touched, in all and in each row, are those the image reaches into by more
  than 1/256. The matrix's origin is taken from the left and bottom of the box around
  them before it is rounded to a float, and positions step from that box's first pixel.
- An image is cut unless it is mirrored or turned by quarters, its other two steps 0 in
  32.32, and none of its sides in the box is over 1/512 off a whole pixel.
- Cut, a pixel that a ramp cuts through has `X * min(Y, 32767) >> 22` of coverage,
  `X = floor(32768 * x)` and `x` the ramps without 1/32768 taken off. The alpha times it,
  over 255, is rounded down. The share of 1/16 is left out only for a mirrored or turned
  image, on an axis whose steps are all whole samples. The last sample counts as its
  premultiplied red, but not as the column neighbour of another where no other row is
  mixed in.
- Uncut, every pixel is covered. The share of 1/16 is kept. A turned image mixes its
  columns first. Both axes take the nearest sample when each steps by exactly 1 or by 4 or
  more, and one by 4 or more. An axis mixes in no neighbour where less than half a step,
  `floor(0.5 * step * 2^32)`, lies between the position and either end. The last sample
  counts as above, unless the image is unscaled at whole pixels, also after reducing,
  with its columns from left to right.

Known differences for images under those transforms, over 2,688 scenes with sides of a
pixel or more, the ones the rules were checked with: 155 differ, and 164 of the same
images do without a shadow. With the shadow recorded alone, 25 differ: 20 rotated or
sheared, several of them under 2 pixels thick, and 5 mirrored or turned. Also:

- Sides under 2 pixels: 76 of 150 scenes, 73 without the shadow.
- Large unscaled images between pixels can leave out the share of 1/16 (4 of 150
  scenes, by up to 16 over the whole shadow).
- One column reduced from three or fewer by `medium` or `high`, at whole pixels: the last
  sample counts as something else, not known.

A held-out set of the same size, recorded after the last change and not looked into: 163
of 2,688 differ, 82 of 150 with sides under 2 pixels and 6 of 150 large unscaled ones.
The largest differences are higher there, up to 255.

Known differences for upright images with shadows, over 3,360 scenes of whole-pixel,
between-pixel and reduced destinations, the ones the rules were checked with. 25 of
them differ:

- Images reduced by `medium` and `high`, 20 scenes, by up to 6 and most along one row:
  edge rows of sides at multiples of 1/4, of the image itself or of what it casts.
- Single rows, columns or pixels of images between pixels, 5 scenes, by up to 148.
- An unscaled image between pixels that covers all that can cast can leave out the
  share of 1/16 (3 of 150 scenes, by up to 13 over the whole shadow).

A held-out set of the same size, recorded after the last change and not looked into: 26
of 3,360 differ. 2 of them are at whole pixels, by up to 84, where the first set had
none; reduced images differ by up to 50, and 13 of 150 covering images by up to 236.

Known differences from CoreGraphics in layers and gradients, over 1,120 held-out
scenes each:

- Layers: 15 of 4,324,470 pixels, by 1, where the coverage of what is in them
  matches. The cause is not known.
- Gradients: 223 of 4,587,286 pixels. 193 are the shadow of one pixel the
  gradient colours differently. The others are nearly all pixels that differ
  without the shadow too.
- After an unbalanced `restore` in a layer, a path clip set outside it covers
  nothing beyond the bitmap or layer it was set in.

Known differences in shapes, over 1,680 held-out scenes and only where the
shapes' coverage matches (203 of 6,519,857 pixels):

- A `fillRect` in `clear` mode sometimes casts nothing in CoreGraphics (57
  pixels, one scene). The condition is not known.
- Boxes and polygons under a rect clip with a side between pixels can differ
  along the clip's sides (105 pixels in four scenes, by up to 170).
- The other 41 pixels differ by at most 4 but for one by 61, mostly by 1.

## Images

`ColorCanvas::drawImage(view, destination, transform)` draws an image as
`CGContextDrawImage` does under a CTM, its first row at the top of `destination`,
which is in user space. The transform is the identity by default. An
`ImageView` points at 8-bit sRGB RGBA with straight alpha, such as
`Graphics::Image`'s, without copying it:

```cpp
auto view = ImageView {image.pixels().data(), image.width(), image.height(), image.width() * 4};
canvas.setInterpolation(Interpolation::low);
auto drawn = canvas.drawImage(view, {10, 10, 200, 100});
```

It returns false, with nothing drawn, for an image or a destination without a
positive finite size and for a transform without an inverse. `standard` (the default)
draws as `low`. `ComputeColorCanvas` also refuses images beyond its limits
(`Lib/eacp/CanvasGPU/README.md`, "Images").

These are the rules of an upright image, whose transform only moves it and scales
it by positive factors:

- Samples are premultiplied first, as `(c * a + 127) / 255`. An unscaled image at
  whole pixels, at a global alpha of 1, composites as a layer does
  (`blendLayer`); any other as a shading does (`blendShading`).
- Nothing outside the rectangle changes, in any mode, and samples clamp to the
  image: an edge never mixes with clear pixels.
- Positions are 32.32 fixed point, stepped from the first pixel drawn. The scales
  are floats, inverted together as a matrix is, so a scale of one axis can
  decide a tie on the other, as at an exact half, where every centre is one:
  `a = sy * (1 / (sx * sy))`, and pixel `p` is at `(p + 0.5) * a - x0 * a`, each
  step rounded to a double and never fused.
- Rows of the image that the clip or the bitmap leaves out are cropped away first:
  those below when they are more than 16, those above when they are 16 or more
  and more than 16 go in all. Positions then start at the first row kept, and
  the rows kept clamp as the image's own do. Columns are not cropped.
- The top row's edge is `y + h * (h * (1 / h))` up from the bitmap's bottom. For a
  height `h` such as 49, 98 or 103, whose product with its inverse is below 1,
  that can fall short, which sends the ties of its rows to the sample before.
- `none` takes the sample under the pixel's centre. `low` mixes in one neighbour
  on each axis, rows first, by 1/2, 1/4, 1/8, 1/16 or nothing. It does the same
  when reducing, with no prefilter, and takes the nearest sample on an axis
  reduced 4 times or more. A pixel an end cuts through takes the end sample.
- A partly covered pixel has `floor(256 * x * y)` of coverage, at most 255, `x` and
  `y` the shares covered, `x` less 1/32768 when partial. Clip coverage multiplies
  it, rounded down.

`medium` and `high` draw as `low` after averaging down each axis whose size is below
0.995 of its samples, `n` samples to `m = ceil(size - 1/256)`:

- Columns come first, then rows, rounded to 8 bits after each:
  `(sum + 8192) >> 14`, held to 0 to 255. The weights are in 16384ths.
- `medium` averages the box `[d * n / m, (d + 1) * n / m]`. Tap `count / 2` takes
  what rounding leaves, `count` including a sample an end only just reaches.
- `high` weighs with Lanczos-2, `sinc(t) * sinc(t / 2)`, over centres that put the
  first and last samples on the ends. The nearest tap counts as 1 and takes what
  rounding leaves; taps outside add to the end samples. To one sample it averages
  as `medium` does. At the end alpha is raised to the pixel's largest colour.
- Which tap is nearest to a centre half-way between two follows from the doubles:
  `i = (m - 1) / (n - 1)`, centres stepped by `1 / i` from 0, and distances
  stepped by `i` from `(ceil(centre - 2 / i) - centre) * i`. Where both come out
  equal, neither counts as 1 and they share what rounding leaves.
- The whole image decides the reduction, whatever the clip, and no rows of a
  reduced image are cropped away. Only the rows and columns drawn are computed.
- Reduced to exactly its size at whole pixels, under a hard clip and at a global
  alpha of 1, `normal` and `sourceAtop` set an opaque bitmap's ignored fourth byte
  to 255.

Any other transform, mirrored axes and quarter turns among them, goes through
`TransformedImageSampler`:

- The matrix from samples to pixels is rounded to floats and inverted in doubles.
  The first pixel drawn has its position rounded down to 32.32 fixed point; the
  steps along a row and between rows are cut towards zero.
- Samples mix as above, along the image's own axes, its rows first. An axis takes
  the nearest sample only where every step that moves along it is 4 samples or
  more. The share of 1/16 is left out only on an unscaled axis of an image that is
  mirrored or turned by quarters, not of a sheared one.
- `medium` and `high` first reduce to the lengths of the matrix's columns.
- Coverage is `floor(256 * u * v)`, at most 255. `u` and `v` are ramps across the
  sides, `clamp(0.5 + d / (|nx| + |ny|))` for a distance `d` and a normal `n`, less
  1/32768 when partial. A pixel that a side's ramp cuts through takes the end
  sample of that axis, and one the parallelogram does not touch is left alone.
- It always composites as a shading, even unscaled at whole pixels.
- No rows are cropped away.

Nothing is kept between draws: each reduces the image again.

Known differences for these transforms, over 3,024 held-out scenes:

- Rotated and sheared: 71 of 2.3 million pixels inside the images, 55 of them in
  one row of one scene. The causes are not known.
- Mirrored and turned by quarters: 7,553 of 2.1 million pixels, about three quarters
  of them in two scenes, by up to 14: there the transform is a sine and cosine
  whose zeros are only nearly so, and one axis alone is unscaled. Most others are
  ties between samples, as at exact halves.
- Edges: 1,179 of 391,940 partly covered pixels, most by a level.
- Sides under 2 pixels: about 4 pixels in 10, by up to 242 levels. The rule is not
  known.

Known differences for `medium` and `high`, over 1,150 held-out scenes each:

- Whole-pixel destinations: one row of one scene by up to 4 for `medium`, 3 pixels
  of one scene by a level for `high`. The causes are not known.
- Sides at multiples of 1/4: an edge row can be a level of coverage off, as for
  `low`, in 11 and 10 of 300 scenes. In the scenes the rules were checked with,
  one column of a `high` one also differs, by up to 4.

Known differences for the other qualities, over 3,748 held-out scenes:

- Whole-pixel destinations: 5 of 1,680 scenes, and one of 12 larger ones, mostly
  in one row or column. Of 616 more scenes at exact ratios, half above all, one
  differs, by a level.
- Exact halves can still take the neighbouring sample in every column, when rows
  are cropped away and the width is one whose product with its inverse is below
  1: about a quarter of such images. Which ones is not known.
- Destinations with sides between pixels, 2 pixels or more: 7 of 840 scenes.
- Sides at exact multiples of 1/256 (halves and quarters among them): the edge
  rows can be a level of coverage off, in 53 of 300 scenes.
- Destinations less than 2 pixels wide or high: 84 of 300 scenes. Below one
  pixel CoreGraphics covers pixels by a rule not worked out, up to 212 levels
  away.

## Glyphs

A glyph is drawn from its outline (taken at `GlyphStyle::outlineEm`, 2048 by
default) scaled to `size` pixels per em. These rules hold at every size; at
whole sizes from 7 to 18 the glyph is also fitted vertically, as below.

- The pen's x moves down onto one of `clamp(ceil((100 / 3) / size), 1, 5)`
  phases per pixel, `floor((x + 0.001) * phases) / phases`; its y moves down
  to a whole pixel, `floor(y + 0.001)`. Nothing else shifts or scales.
- Curves are halved at t = 1/2, 16 halvings at most, until their second
  derivative is at most 1.6 pixels along each axis: for a quad, twice the
  larger of `|P0 - 2 P1 + P2|` per axis; for a cubic, six times the larger of
  its two second differences, so 0.8 and 0.2667 pixel. Hinting in CFF fonts
  (stems, blue zones) changes nothing.
- The contours fill by the general route with the non-zero rule, never the
  box route.
- Font smoothing has a level from the ink's luminance, Rec. 709 weights on
  the sRGB-decoded channels: the number of 1/8, 3/8, 5/8 and 7/8 it reaches.
- Smoothing moves each flattened edge outwards by `a` along each axis its
  outward normal points into, `a * (sign(nx), sign(ny))`, and joins two
  edges whose moves differ with a straight line between the two moved
  copies of their shared point. Everything then moves up by `a`. `a` is
  `min(size * (0.0058083 + 0.0025 * level), 0.3002)` pixel.

### Grid fitting

CoreText fits a glyph vertically when its pixels per em (point size times
the font matrix and CTM scale) is exactly a whole number from 7 to 18 and
the scale is uniform and positive: so at 2x, 3.5 to 9 points in half points,
never 9.5 and above. Antialiasing off, `CTFontCreatePathForGlyph` and
fractional sizes are never fitted. A font is fitted only if it has glyphs
named `o` and `X`; their tops `x` and `c` and the font's bounding-box top
`t` (`GlyphStyle::zones`, in outline units) are all the first of two fits
reads.

A font whose `meta` table has an `appl` entry starting `00 00 00 02`
(Helvetica, Helvetica Neue, Times, Menlo, Geneva, Monaco, Lucida Grande and
Avenir) gets the second fit, every other font the first. This library does
not read fonts: the caller sets `GlyphZones::fit`, the first by default.

Every glyph of a font and size gets the same map of heights `y` above the
baseline; x never changes.

The first fit, with `a` the smoothing outset (0 unsmoothed), `T = 2a`, and
`h = (c - x) / 2` (all in pixels):

- `X = floor(x + 0.0175 * size + 0.5)`, from the unsmoothed `x`.
- With `r1 = (X - h) / (x + T - h)`, the cap height moves to the first of
  `ceil(c + T)` and `floor(c + T)` whose `r2 = (C - X - h) / h` has
  `r2 >= 0.75` and `r2 - r1 <= 0.3`; with neither it stays at `C = c + T`.
- The shift `y' - y` is piecewise linear through `(h, 0)`,
  `(x, X - x - T)`, `(x + h - T, C - c - T)`, `(c, C - c - T)` and
  `(max(t, c), 0)`, constant beyond the ends: descenders and everything
  below `h` never move.
- Unsmoothed, the map moves the outline's points, control points included,
  before the curves are flattened.
- Smoothed, each curve piece first moves whole by the smoothing offset of
  its chord, as above, then the map moves every point with `y` taken `a`
  below it, then the curves are flattened: the smoothed tops of `o` and `X`
  land on `X` and `C`.

Unsmoothed, the map holds to 1/255 on synthetic boxes at every fitted size
and on DejaVu Sans, Georgia and Times New Roman wherever the cap decision is
right. The decision is wrong at 4 of the 24 font and size pairs of Georgia
and Times New Roman (Georgia 13 and 16, Times New Roman 11 and 17), where
CoreText leaves the cap height unfitted; no threshold on `r1` and `r2`
separates them.
Smoothed text is approximate: round tops at the x-height come out up to
48/255 short and the cap decision misses more often.

The second fit, with `a` and `T` as in the first, `round(v) = floor(v + 0.5)`,
`w = min(W * size, (c - x) / 2)` and `B = 0.01513 * size` (all in pixels):

- `W` is the font's knot width, a fraction of the em
  (`GlyphZones::knotWidth`, 83.6/2048 by default).
- There are two candidates for `(X, C)`: raised, `(round(x + 2B),
  round(c + 2B))`, and plain, `(round(x), round(c))`.
- With `r1 = (X - w) / (x - w)` and `r2 = (C - X - w) / (c - x - w)`, a
  candidate's `C` stands if `r2 >= 0.75` and `r2 - r1 <= 0.3`; otherwise the
  cap height stays at `c`.
- If both have the same `X`, raised is taken. Otherwise the one with the
  lower `|X - x - B| / (x - w) + g` is, raised on a tie, where `g` is
  `|r2 - 1|` if `C` stands, else `|round(c - x) - (c - x)| / (c - x - w)` for
  `X` above `x` and `(x + 0.016 * size - X) / (c - x - w)` for `X` at or below
  it.
- Smoothing changes neither `X` nor the candidate taken, both chosen from the
  unsmoothed `x` and `c`. A `C` that stands is tested once more, with
  `r1 = (X - T - w) / (x - w)` and `r2 = (C - X - w - T) / (c - x - w - T)`
  against the same limits. A cap height that fails either test stays at
  `C = c + T`.
- The shift is piecewise linear through `(w, 0)`, `(x, X - x - T)`,
  `(c - w - T, C - c - T)`, `(c, C - c - T)` and `(max(t, c), 0)`, constant
  beyond the ends, and moves points as in the first fit: the outline's when
  unsmoothed, else those of the curve pieces smoothing has moved whole, with
  `y` taken `a` below them, and the curves are flattened afterwards.
- Zones with `x - w` or `c - x` below 1/256 pixel stay unfitted, and so does
  the cap height where `c - x - w - T` is not positive. Those limits are this
  library's, not measured from CoreText.

These constants, like the widths below, were measured on macOS 27.2.1 from
CoreText's output. `W` by font:

| Font | `W` |
|---|---|
| Helvetica | 85/2048 |
| Times | 37.5/2048 |
| Menlo | 82.5/2048 |
| Geneva | 83.5/2048 |
| Monaco | 76.5/2048 |
| Lucida Grande | 77/2048 |
| Helvetica Neue | 78/1000 |
| Avenir | 64/1000 |

With these widths unsmoothed Helvetica, Times, Menlo and Geneva come within
1/255 at every fitted size but Geneva 13. The default `W` keeps that bound
for Helvetica, Menlo and Geneva; Times, whose `W` is less than half of it, is
then up to 36/255 off.

Smoothed, the same four fonts come within 50/255 at every fitted size but
Geneva 13, on glyphs with curves; their straight-sided glyphs come within
9/255, as smoothed ones that are not fitted do.

The wrong candidate is taken at Geneva 13 and Monaco 13 (`X` is 7, CoreText's
is 8) and at Avenir 7 (4, CoreText's is 3): up to 243/255 off. Smoothing
inherits the choice: smoothed Geneva 13 is up to 241/255 off.

Not modelled, fitted or not: where a smoothed curve's tangent is
vertical or horizontal, CoreText often leaves out a notch of area `a²` or
`2a²` (up to 47/255 in one pixel at `a = 0.3`). Moving a probe circle by
1/20 pixel switches the notch on and off, so it is not translation
invariant; corners of straight edges never get one, and offsetting curve
pieces before flattening does not produce it.

## Bad input

NaN, infinities, huge values and near-zero lengths give one result on every
machine, the same on `AlphaCanvas`, `ColorCanvas`, `ComputeCanvas` and
`ComputeColorCanvas`, in bounded time and memory. Where CoreGraphics' own
result is clear and repeatable it is matched ("CG"); elsewhere the rule is
this library's own ("ours"), most often: the call draws nothing and the state
is unchanged. CoreGraphics' results come from its public API, each case run
alone with a time limit, since it may hang on bad input.

| Input | CoreGraphics | Here | |
|---|---|---|---|
| A fill's path with a NaN or infinite coordinate | draws parts of the path, which parts depending on the curve type | draws nothing | ours |
| A raw polygon (`rasterize`, `buildEdgePieces`, `ParallelRasterizer::buildEdges`) with a NaN or infinite coordinate | takes no polygons | draws nothing; the other polygons beside it are drawn | ours |
| A clip's path with a NaN or infinite coordinate | the clip covers nothing | the clip covers nothing until the matching restore | CG; a rect with an infinite side clips in CG as a rect reaching past the bitmap, here it covers nothing |
| A path reaching about 1e9 pixels or more | a fill or stroke draws nothing (at no clean threshold) | the path as given, its edges cut at the bitmap's sides and not clamped; an edge's place there is out by up to about 2^-51 of its reach | ours |
| A clip rect with a finite side beyond 2^31 pixels | not measured | reaches past the bitmap; under a shadow the side counts as lying between pixels | ours |
| Rounded rect corner negative | a plain rect | a plain rect; NaN too | CG; NaN and infinite corners are ours |
| Stroke transform with a NaN or infinite part, or overflowing the path to one | draws nothing | draws nothing | CG |
| Stroke transform of determinant 0 | draws nothing | draws nothing | CG |
| Line width NaN, infinite, 0 or below | NaN, infinite, 0: nothing; below 0: the setting is ignored | nothing | CG but for widths below 0, which have no earlier setting here to keep |
| Line width huge but finite | 1e300 draws nothing, 1e10 to 3e38 cover the bitmap | the outline as built, often overflowing to infinities and then nothing | ours |
| Miter limit NaN | as an infinite limit | as an infinite limit | CG |
| Miter limit below 0 | bevels, as 0 does | bevels, as 0 does | CG |
| Dash phase NaN | a solid line | a solid line | CG |
| Dash phase infinite, or above about 1e30 | hangs | infinite: a solid line; finite: taken modulo the pattern exactly | ours |
| Dash length negative or NaN, or all zero | a solid line | a solid line | CG |
| Dash length infinite | a dash or gap to the end of the path | a dash or gap to the end; a negative phase starts at the pattern's start | CG |
| Dash lengths adding up to less than a pixel along a line wider than one pixel | a solid line (along the line: the device length over the user length) | a solid line, the scale measured over the whole path for a transform other than a similarity | CG; the whole-path measure is ours where a non-uniform transform stretches the path's segments differently |
| Fine dashes on a thin line (1e-9 on a 30-pixel line) | partial coverage | dashed as given up to `largestDashCount` | ours |
| More than `largestDashCount` (2^16) dashes and gaps along the whole path (1e-300 dashes, a 1e12-pixel line in 1-pixel dashes) | a solid line; a line reaching 1e9 pixels: nothing | a solid line | CG for the solid cases, ours otherwise |
| Flattening tolerance (`flatten`) 0, below or NaN | (flatness: NaN and large flatten coarsely, 0 and below finely) | halves each curve to the depth limit, 65,536 lines | ours; the canvases take no tolerance |
| Fill or stroke colour part, or global alpha, NaN | 0 | 0 | CG |
| Colour part or alpha below 0 or above 1, infinite | clamped to 0 to 1 | clamped to 0 to 1, each before they multiply | CG |
| Shadow colour part NaN; shadow alpha NaN | not measured | 0; no shadow | ours |
| Shadow colour part or alpha below 0 or above 1, infinite | not measured | clamped to 0 to 1, each before they multiply | ours |
| Shadow offset NaN | not measured | 0 | ours |
| Shadow offset infinite, or beyond 2^24 pixels | not measured | 2^24 pixels | ours |
| Shadow blur NaN or below 0 | not measured | a sharp shadow | ours |
| Shadow blur infinite, or above 16,384 pixels | not measured | 16,384 pixels, too faint to show | ours |
| Layer rect (`beginLayer(rect)`) with a NaN or infinite part | not measured | the layer is empty: what is drawn until its `endLayer` is lost | ours, as for a clip |
| Layer rect with a finite side beyond 2^31 pixels | not measured | reaches past the bitmap | ours |
| `endLayer` with no layer open | not measured | a `restore`; with no state saved, nothing | ours |
| fillRect with a NaN | draws nothing | draws nothing | CG |
| fillRect with an infinite side, or one beyond 2^31 pixels | reaches past the bitmap | reaches past the bitmap; an infinite origin with the opposite infinite size is NaN, so nothing | CG |
| fillRect of negative size | the rect spanned | the rect spanned | CG |
| Gradient point, radius or transform NaN or infinite | draws nothing | draws nothing | CG |
| Radius below 0 | draws, by a rule not found | draws nothing | ours |
| Gradient longer than `largestGradientCells` (2^22 - 1) cells, about 4.2 million pixels | draws | draws nothing | ours |
| Linear positions of 2^61 or more over the covered pixels (a gradient a 1e-12 of a pixel long, or under a CTM of scale 1e-12) | draws | draws nothing | ours |
| Stop location NaN, infinite or outside 0 to 1, or no stops | draws nothing; NaN: a few pixels | draws nothing | CG |
| Stop colour part NaN | 0 | 0 | CG |
| Stop alpha NaN | almost nothing | 0 | ours |
| Stop colour part or alpha out of 0 to 1 | clamped | clamped | CG |
| Glyph size NaN, infinite, 0 or below | NaN, infinite: nothing; 0 and below: the font's default size | nothing | CG for NaN and infinite |
| Glyph size huge but finite | nothing from 1e5 | the outline as scaled, each curve in at most 65,536 lines, cut at the bitmap's sides and not clamped; nothing where a point overflows | ours |
| Glyph in canvas text (`eacp-text`, which sizes a bitmap to each glyph) of a size, or with ink of a width or height, above `largestCanvasMaskSide` (16,384) pixels | nothing from 1e5 | nothing, in an empty bitmap | ours |
| Mask of a UI `PathShape` (`eacp-ui`, which sizes a mask to each path) with a NaN or infinite coordinate, or a side above `largestCanvasMaskSide` pixels | not applicable | nothing, in an empty mask; the shape counts as dropped for the side alone | ours |
| Glyph pen NaN | draws at another place | nothing | ours |
| Glyph pen infinite or far | nothing | nothing | CG |
| Bitmap side below 0, or more than 2^31 - 1 pixels | no bitmap | `std::length_error` (`ComputeCanvas`: `std::logic_error` past its own limits) | ours |

A thin line's segment whose centre stays off the bitmap, or lies 2^30 pixels
or more from it, draws nothing.
