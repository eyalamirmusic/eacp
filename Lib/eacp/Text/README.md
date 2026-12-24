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
`Canvas`, which fills CoreText's outlines with `eacp-canvas`. Set it with
`TextRenderer::setGlyphEngine`, `GlyphAtlas::setGlyphEngine` or
`FontRequest::engine`; a change clears the atlas. It changes pixels only:
shaping, metrics and each glyph's bitmap bounds stay CoreText's, as do colour
glyphs and glyphs without an outline.

Only Apple platforms support `Canvas`; elsewhere it draws as `Platform`, and
`supportsGlyphEngine` tells which. `Canvas` always smooths glyphs, at the
weight CoreText gives the tone.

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
advance. `letterSpacing` is added between clusters, so ligatures and marks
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
