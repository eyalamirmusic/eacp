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
| `RectRaster.h` | `findAxisAlignedBox`, `rasterizeBox`, `rasterizeFillRect`: the rectangle routes. |
| `Rasterizer.h` | `rasterize(path or polygons, rule, w, h)`: picks the route. |
| `Mask.h` | `Mask`, `multiply` (clip), `compositeOver` (one fill over another). |
| `Glyph.h` | `rasterizeGlyph(outline, style, pen, w, h)`: a glyph from its outline, as CoreText draws it with subpixel positioning, plain or with font smoothing. `GlyphStyle`. |
| `AlphaCanvas.h` | `fill`, `fillRect`, `fillGlyph`, `clip`, `save`/`restore` on one mask. |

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
- A path of one four-corner contour of lines whose sides, snapped, run
  horizontal and vertical (a vertical side may lean less than 1 in 4096)
  fills its bounds by the box route: per axis and pixel an 8-bit length,
  `floor(low / 16)` off the bottom and `ceil(high / 16) - 1` at the top, the
  two multiplied and divided by 255, rounding down. A side ending at 254 in a
  pixel its other edge fills reads 255 when the other axis is full.
- `fillRect` snaps to 1/256 pixel, takes one unit off each axis's covered
  length and multiplies the two, divided by 255.
- Clips multiply in order, `(a * b + 127) / 255`, and the fill is multiplied
  by the result; each fill lands source-over, `src + dst * (255 - src) / 255`.

## Glyphs

A glyph is drawn from its outline (taken at `GlyphStyle::outlineEm`, 2048 by
default) scaled to `size` pixels per em. These rules hold for unhinted sizes:
fractional sizes, 6 and below, and 19 and above. CoreText grid-fits integer
sizes from 7 to 18 vertically, which this does not do.

- The pen's x moves down onto one of `clamp(ceil((100 / 3) / size), 1, 5)`
  phases per pixel, `floor((x + 0.001) * phases) / phases`; its y moves down
  to a whole pixel, `floor(y + 0.001)`. Nothing else shifts or scales.
- Quads are halved at t = 1/2 until the larger of `|P0 - 2 P1 + P2|` per
  axis is at most 0.8 pixel, 16 halvings at most; cubics until both of their
  second differences are.
- The contours fill by the general route with the non-zero rule, never the
  box route.
- Font smoothing has a level from the ink's luminance, Rec. 709 weights on
  the sRGB-decoded channels: the number of 1/8, 3/8, 5/8 and 7/8 it reaches.
- Smoothing moves each flattened edge outwards by `a` along each axis its
  outward normal points into, `a * (sign(nx), sign(ny))`, and joins two
  edges whose moves differ with a straight line between the two moved
  copies of their shared point. Everything then moves up by `a`. `a` is
  `min(size * (0.0058083 + 0.0025 * level), 0.3002)` pixel.
