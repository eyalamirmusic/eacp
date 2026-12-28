# SVG

Parses SVG markup and draws it as one `UI::Component`, the same on every
platform.

## Usage

```cpp
SVG::SVGComponent document;
document.setDocument(*SVG::parseXML(markup));
host.setRootComponent(document);
```

`setDocument` copies the parsed tree; the caller's element need not outlive
it. The document is fitted to the component's bounds by its own
`preserveAspectRatio` (default `xMidYMid meet`: uniform and centred), and
`documentToComponent()` maps document units onto the component's points, for
hit-testing or placing things over the artwork. `getDocumentWidth()` and
`getDocumentHeight()` give the intrinsic size; a percentage width or height on
the root counts as none, falling back to the viewBox or to 300x150.

`SVG::renderToImage(markup, width, height)` draws a document into a
straight-alpha RGBA image on the main thread, and returns an invalid image
without a GPU device or valid markup. Pictures under 256x256 pixels share one
`ComponentHost`, kept until the app shuts down and emptied after each picture;
a larger one, one with more than 1024 shapes, or one drawn while another is
being drawn takes a host of its own.

## Cost

Every shape is a coverage mask, rasterized on the GPU when the component is
sized. A document that is not being resized costs nothing more to redraw; a
resize rebuilds every mask. An element that is both filled and stroked is two
masks. A `<use>` is built again at each use site, so it costs as much as
writing the element out.

The counters on `SVGComponent` (`getShapeCount`, `getClipMaskCount`,
`getDroppedShapeCount`, `getTotalMaskArea`, ...) report what a document cost;
a dropped shape is one the coverage atlas had no room for and is missing from
the picture.

## Supported

- Shapes, `<path>`, `<text>`, `<image>` with a base64 `data:` URI, `<use>`,
  `<symbol>`, nested `<svg>`, `<pattern>` fills.
- Presentation attributes and the `style` attribute; a `style` declaration
  wins over the attribute of the same name. Percentages resolve against the
  nearest viewport.
- Gradients: linear and radial, any number of stops, all three spread
  methods, both unit systems, `gradientTransform`, and `href` inheritance. A
  radial's focal point is ignored.
- Clip paths: any number of shapes, their own transforms, `<use>` inside
  them, both unit systems, `clip-rule`. Where a clipped group holds a clipped
  element, the inner clip is exact and the outer one clips to its bounding
  box unless it is a rectangle. Text is clipped by the clip's bounding box,
  not its shape.
- Opacity: on a shape it scales the colour; on a container the group is drawn
  into a texture of its own and faded once, so overlaps inside it stay solid.

Text is placed by its baseline origin only: a rotated or skewed transform
moves the text but does not rotate it.

Not supported: `<mask>`, `<style>` elements and CSS selectors, filters. An
element using one is drawn without it.
