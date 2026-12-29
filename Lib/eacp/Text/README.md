# Text

Shapes, rasterizes and draws text on the GPU, the same way on every platform.
Shaping and rasterizing are the platform's: CoreText on Apple, DirectWrite on
Windows, `android.graphics` on Android (one code point at a time: no kerning,
ligatures or complex-script shaping, and colour glyphs drawn as masks), and
FreeType with HarfBuzz on Linux (faces through fontconfig) and the web (the
bundled fonts and those registered with `registerMemoryFont`).

## Usage

```cpp
Text::TextRenderer text;

text.setViewport({bounds.w, bounds.h}, backingScale());
text.begin();
text.draw("hello", {10, 20}, Graphics::Color::white());
text.flush(pass);
```

Once per frame: `setViewport`, `begin`, any number of `draw` calls, then
`flush`, which uploads new glyphs and must come before the pass samples the
atlas. A pen is x at the string's left edge and y on the baseline; `draw`
returns the advance, so differently coloured runs can be chained along a
line. Sizes and positions are logical points; the scale given to
`setViewport` is device pixels per point, and a change of it re-rasterizes
everything.

Every `Font` drawn in a frame shares one atlas and one batch: a heading, a
caption and a monospace log cost one draw. Sizes within
`faceSizeTolerance` share a face.

## Recorded layouts

`layoutInto` lays a string out into `PlacedGlyph`s without queueing it and
needs no `begin()`. `drawGlyph` queues them later, in any colour and moved by
an offset; the pen is snapped to the device pixel after the offset is added.
A `PlacedGlyph` names its glyph, not atlas texels, so it survives the atlas
being cleared. A `GlyphSlot` taken from a `GlyphAtlas` does not: re-request
slots when `generation()` changes.

`drawMasks` is `drawGlyph` for a renderer of its own, such as a compute
canvas. It uploads the masks and colour glyphs needed and passes them as
`GlyphMask`s, texels of an atlas texture and the whole device pixels they cover,
with a `shared_ptr` to the texture and its `GlyphFormat`. They arrive in the
string's order, a list for each run of one format, and in more lists where they
overflow the largest atlas together. The caller tints masks; a colour glyph is
drawn in its own colours, of straight alpha, times the text colour's alpha. While the
pointer is held those texels stay as they are: an atlas that grows or clears
moves to another texture, and only adds glyphs to free room in a held one. Let go
of the pointer once the GPU work that reads it is submitted.

## The atlas

`GlyphAtlas` holds glyph masks in an R8Unorm texture, tinted at draw time,
and colour glyphs (emoji) in an RGBA8 one, drawn as they are. When full it
doubles up to its maximum size with every slot kept; at the maximum it
clears and `generation()` ticks. Face indices from `findOrAddFace` stay valid
for the atlas's lifetime, across scale changes.

A mask glyph is rasterized at a few positions within a pixel and for the
`TextTone` of its colour, each its own slot, so text lands on whole device
pixels and stays sharp. `subpixelGrid()` gives the positions: the nearest of
`subpixelPhases`, or on Apple platforms CoreGraphics' own, from five for small
text down to one from 33⅓ device pixels, the pen taking the one to its left.
Coverage is grayscale, never subpixel LCD.

`GlyphAtlas` takes a `FaceFactory`; `rasterizerFaceFactory()` builds a
`GlyphRasterizer` per face, and a test can pass a stub `GlyphSource`.

## Glyph engines

`GlyphEngine` picks what rasterizes mask glyphs: `Platform`, the default, or
`Canvas`, which fills the font's outlines with `eacp-canvas` for CoreGraphics'
look on every platform that supports it. Set it with
`TextRenderer::setGlyphEngine`, `GlyphAtlas::setGlyphEngine` or
`FontRequest::engine`; a change clears the atlas. Shaping stays the platform's,
as do glyphs without an outline and every glyph of a colour font.

| Platform | `Canvas` | Outlines |
|---|---|---|
| Apple | yes | CoreText |
| Desktop Linux, web | yes | FreeType, unhinted |
| Windows | yes | DirectWrite, unhinted |
| Android | no, draws as `Platform` | |

`supportsGlyphEngine` tells which. `Canvas` always smooths glyphs, at the
weight CoreText gives the tone, and `drawsAsCoreGraphics` tells whether glyphs
take CoreGraphics' subpixel positions and tones, as under either engine on
Apple. There a glyph's bitmap bounds are the same under both engines; elsewhere
they follow the smoothed and fitted outline.

Synthetic styles look the same on every platform `Canvas` supports, whatever
`Platform` draws there:

- An italic leans by `syntheticItalicAngle` and is never fitted. DirectWrite
  leans one by about 19 degrees.
- A bold widens stems by `syntheticBoldRatio` of the em and keeps every height.
  DirectWrite raises the tops of glyphs as well. Apple makes no bold of its own.

Under `Canvas` a font's ascent, descent and leading are CoreText's on every
platform, so a line is as tall as on a Mac. `Platform` keeps its own, which on
Windows are often the `OS/2` table's:

1. The `hhea` table's ascender, descender and line gap, unless the ascender is
   zero, or the font both sets `USE_TYPO_METRICS` and has a `STAT` table.
2. Otherwise the `OS/2` table's typographic three, unless that ascender is zero.
3. Otherwise its `usWinAscent` and `usWinDescent`, with no leading.

A descent is positive whatever its sign in the font, and a leading may be
negative. A variable font's `MVAR` changes to these are not applied; CoreText
applies them.

A font with an `opsz` axis is shaped, measured and drawn at its point size,
clamped to the axis, whatever the device scale. On Windows only `Canvas` does
this, so there such a font's advances differ from `Platform`'s; every other
advance is the same under both engines. Fallback faces keep the optical size the
platform gives them.

From one font file, DejaVu Sans or DejaVu Sans Bold, the masks on Windows and
Linux are within 6/255 of each other. DejaVu Sans' synthetic styles from 7 to 48
pixels per em are within 8/255, but for 8 masks in about 20,000, which differ by
up to 43/255.

A new platform supplies outlines without synthetic styles and
`Canvas::GlyphZones`; `CanvasGlyphs.h` has the rest: `withSyntheticStyles`, the
style, the fit from the font's `meta` table, the knot widths, and
`drawCanvasMask`, which sizes and fills the bitmap.

At whole sizes from 7 to 18 device pixels per em glyphs are fitted to the
pixel grid (`Lib/eacp/Canvas/README.md`, "Grid fitting"). San Francisco, SF
Mono, Helvetica Neue, Menlo and Times at 11 and 13 pixels come within 52/255
of CoreText's masks, and most pixels within 8/255. Most other sizes and system
fonts come within 70/255, but these place the x-height or the cap height on
another pixel row than CoreText, so whole rows differ:

| Font | Pixels per em |
|---|---|
| San Francisco Light, Regular, Italic | 8 |
| San Francisco Medium | 8, 17 |
| SF Mono | 8 |
| Geneva, Monaco | 13 |
| Avenir | 7 |
| Georgia | 13, 14, 16 to 18 |
| Times New Roman | 11, 17, 18 |

## Fonts

`Font::weight` and `FontVariant::weight` are on CSS's 100 to 900 scale. An
italic asked of a family with no italic face is sheared by
`syntheticItalicAngle` unless `synthesizeItalic` is false; the shear moves no
advance. On Windows, DirectWrite leans it by about 19 degrees under `Platform`.
A variable font with no italic, such as Bahnschrift, leans at the weight asked
for under both engines.
`letterSpacing` is added between clusters, so ligatures and marks
keep their positions, and costs no glyphs.

`defaultMonospaceFamily()` is the platform's stock fixed-pitch face.
`GlyphRasterizer::resolvedFamily()` reports the substitute a platform chose
for a family it lacks, which is how a caller holding a list of families finds
the first one installed.

`registerMemoryFont` registers a font held in memory process-wide; the bytes
are copied. The returned family is the one a `FontRequest` resolves, which
may differ from the name the caller knew it by.

## Bidi

`bidiRuns` applies the Unicode Bidirectional Algorithm (UAX #9) to a
paragraph and returns its level runs in visual order, as byte ranges covering
the whole text. The FreeType rasterizer uses it; CoreText and DirectWrite
reorder inside their own shapers, so `GlyphRasterizer::shape` returns
visually ordered glyphs on every platform.
