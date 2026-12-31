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
and colour glyphs (emoji) in an RGBA8 one, drawn as they are. Each page
allocates nothing until its first glyph and grows on its own, so the two can
differ in size: read it from the texture, or from `size(format)`. A full page
doubles up to the maximum size with every slot kept; at the maximum that page
clears, the other keeps its glyphs, and `generation()` ticks. Face indices
from `findOrAddFace` stay valid for the atlas's lifetime, across scale
changes.

A mask glyph is rasterized at a few positions within a pixel and for the
`TextTone` of its colour, each its own slot, so text lands on whole device
pixels and stays sharp. `subpixelGrid()` gives the positions: the nearest of
`subpixelPhases`, or on Apple platforms CoreGraphics' own, from five for small
text down to one from 33⅓ device pixels, the pen taking the one to its left.
Coverage is grayscale, never subpixel LCD.

`GlyphAtlas` takes a `FaceFactory`; `rasterizerFaceFactory()` builds a
`GlyphRasterizer` per face, and a test can pass a stub `GlyphSource`.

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

## Fallback faces

A character the requested face lacks is drawn from a face the platform picks.
`TextRenderer::measureWithFaces` returns the width `measure` does and each
face the text is drawn in, once, with its family and its metrics in points at
the font's size:

```cpp
const auto measured = text.measureWithFaces("Latin 漢字", font);

for (const auto& [face, fallback]: measured.faces)
    ascent = std::max(ascent, face.metrics.ascent);
```

The requested face is listed only when it draws a glyph, `fallback` false and
its metrics those of `metrics(font)`; text drawn wholly in another face lists
that one alone, and empty text none. A character no face has counts for the
face that draws its placeholder.

Underneath, `GlyphSource::faceMetrics` answers for the `GlyphKey::font` of a
glyph it shaped. Android does not tell which face drew a character, so there
every glyph counts for the requested one, as it does for a `GlyphSource` that
does not override `faceMetrics`.

## Bidi

`bidiRuns` applies the Unicode Bidirectional Algorithm (UAX #9) to a
paragraph and returns its level runs in visual order, as byte ranges covering
the whole text. The FreeType rasterizer uses it; CoreText and DirectWrite
reorder inside their own shapers, so `GlyphRasterizer::shape` returns
visually ordered glyphs on every platform.
