# VideoView

`Video::VideoView` is a `GPU::GPUView` that draws a video stream. The frame
for the current time is wrapped zero-copy as a texture where the decoder
hands over a native buffer, or uploaded from main memory otherwise, and drawn
through the sprite renderer.

## Driving it

```cpp
Video::VideoView view;
view.attach(player);    // the view runs the clock
view.attach(stream);    // the caller runs the clock
view.setTime(seconds);
```

- `attach(Player&)` advances the player once per display refresh and renders
  continuously: what a media player wants.
- `attach(FrameStream&)` draws whatever time `setTime()` was last given, and
  renders on demand: `setTime()` repaints, and so does a frame that arrives
  after it was asked for, as after a seek. The clock is the caller's: a
  game's simulation time, an editor's playhead.

The view owns neither. Keep the player or stream alive while it is attached,
or `detach()`.

## Overlays

Override `drawOverlay` to draw a scrub bar, subtitles or guides in the same
render pass, after the frame. `imageArea` is the rect, in logical points, the
video fills, and empty when no frame was drawn. The pass comes with the
sprite renderer so an overlay can bring its own renderer, such as
`Text::TextRenderer`.

## Placement

`setFit` chooses how the frame fills the view when the aspect ratios differ,
and `setMirrored` flips the displayed image horizontally. A track's display
rotation is applied before the fit, so a portrait clip stored landscape is
letterboxed as the portrait it is shown as; `displaySize` and
`computePlacement` expose that geometry.

## Upload mode

`UploadMode::Auto` prefers the zero-copy path and falls back to a CPU upload;
`ZeroCopy` and `Copy` force one path. `lastFrameWasZeroCopy()` reports which
one the last frame took.
