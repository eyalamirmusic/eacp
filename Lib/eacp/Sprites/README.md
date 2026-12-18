# Sprites

A 2D renderer for textured quads, fills, outlines, lines and NV12 video
frames, built on the GPU module's portable API.

## Usage

```cpp
sprites.ensure(frame.logicalSize(), sampleCount());
auto pass = frame.beginPass({background});
sprites.begin(pass);
sprites.fillRect(...);
sprites.drawTexture(...);
// the pass ends; anything still queued is drawn with it
```

A view holds one `SpriteRenderer` by value and calls `ensure()` at the top of
every `render()`, before `begin()`. A renderer drawing into a texture passes
`GPU::pixelFormatFor(that texture's format)` as its colour format.

Draws are in logical units, as floats; nothing is snapped to pixels.

## Drawing

Every quad is a parallelogram: an origin plus two edge vectors.
`drawTextureQuad` takes that general form, for orientations such as a video
track's 90-degree rotation that a flip cannot express.

Quads are drawn in the order they are issued. `end()` is optional: the pass
draws whatever is still queued when it ends. Call `flush()` before changing
pass state by hand (`RenderPass::setScissorRect`, your own pipeline); the
renderer's own scissor calls flush for you.

A queued quad does not retain its texture: keep the texture alive until the
pass ends, or `flush()` before releasing it (a wrapped camera or video frame,
say).

Everything is alpha-blended. Sampling defaults to `Nearest` (pixel art, 1:1
blits); pass `Linear` for anything scaled by an arbitrary factor.

## Video

`drawNv12Quad` draws an NV12 frame's luma and chroma planes with a
`YuvTransform` supplied per draw. The Video module derives one from a frame
(`Video::YuvTransform`, the same fields):

    R = y + redV * v
    G = y - greenU * u - greenV * v
    B = y + blueU * u

## Fit

`fitRect` places an image in an area under `Fit::Stretch`, `Contain`
(letterboxed) or `Cover` (cropped), centred.
