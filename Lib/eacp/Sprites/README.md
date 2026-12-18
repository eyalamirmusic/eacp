# Sprites

A 2D renderer for textured quads, fills, outlines, lines and NV12 video
frames, built only on the GPU module's portable API (shader EDSL, textures,
render pass), so it has no platform-specific sources.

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
every `render()`. Changing the logical size is cheap (it is a uniform); a new
sample count drops the pipelines to be rebuilt on next use. A renderer
drawing into a texture passes `GPU::pixelFormatFor(that texture's format)` as
its colour format.

Draws are in a logical space the shader maps to clip space, all in floats, so
callers keep sub-pixel precision and snap only where they choose.

## Batching

Every quad is a unit quad (`SpriteVertex`) mapped onto a parallelogram: an
origin plus two edge vectors. Axis-aligned rects, flipped or rotated textures
and thick lines are all special cases; `drawTextureQuad` exposes the general
form because orientations such as a video track's 90-degree rotation cannot be
expressed as a flip.

Everything that varies per quad lives in `SpriteInstance`, so a run of quads
sharing a texture and sampling is one instanced draw. A quad is queued onto
the open run, and the run is drawn as soon as the next quad cannot join it: a
different texture or sampling, a scissor change, a logical-size change, a
video quad, or the end of the pass. Order is never rearranged, since with
blending on, order is the picture.

`begin(pass)` joins the pass as a `RenderPass::Participant`, so the pass draws
whatever is still queued when it ends; `end()` is optional. A caller that
changes pass state by hand (`RenderPass::setScissorRect`, its own pipeline)
calls `flush()` first, or quads queued before the change are drawn under the
new state. The renderer's own scissor wrappers flush themselves.

A queued quad refers to its texture without retaining it: keep the texture
alive until the pass ends, or `flush()` before releasing it (a wrapped camera
or video frame, say). Temporaries are rejected at compile time.

Untextured primitives draw a 1x1 white texture tinted with the fill colour, so
they share the textured pipeline and batch with each other.

## Pipelines

Everything is alpha-blended. There is one pipeline per sampling configuration,
sprite and NV12, each compiled on first use, so an app that never draws video
never compiles the YUV shader. Sampling defaults to `Nearest` (pixel art, 1:1
blits); pass `Linear` for anything scaled by an arbitrary factor.

## Video

`drawNv12Quad` samples a frame's two NV12 planes (full-size luma, half-size
Cb/Cr) with the same 0-1 coordinates; the linear filter on the chroma plane is
the upsampling. The conversion is supplied per draw as a `YuvTransform`,
because the matrix and coding range belong to the video track. The Video
module derives one from a frame (`Video::YuvTransform`, mirrored field for
field) and `Video::toImage` runs the same arithmetic on the CPU:

    R = y + redV * v
    G = y - greenU * u - greenV * v
    B = y + blueU * u

The NV12 shader is the sprite shader's parallelogram and tint with a different
fragment colour. It is not instanced: a video frame is one quad per draw, so
the quad stays in uniforms.

## Fit

`fitRect` places an image in an area under `Fit::Stretch`, `Contain`
(letterboxed) or `Cover` (cropped), centred. It is shared by every view that
puts a video-shaped texture on screen (`CameraView`, `VideoView`).
