# CameraView

A GPU view that draws a `Cameras::Camera`'s live feed, with an overlay drawn
in the same pass.

## Usage

```cpp
struct PreviewView final : Cameras::CameraView
{
    void drawOverlay(Sprites::SpriteRenderer& sprites,
                     const Graphics::Rect& imageArea) override
    {
        // landmarks, boxes, ... aligned to imageArea
    }
};

view.attach(camera);
camera.start(config);
```

The view does not own the camera: keep the camera alive while it is
attached, or `detach()` it first. The view follows the `Camera` object, not
its capture session, so it stays attached across a `stop()` and `start()`.

`drawOverlay` runs on the main thread after the camera image, in the same
render pass. `imageArea` is the rect, in logical points, the image fills; it
is empty when no frame was drawn.

## Options

- `setFit`: how the frame fills a view of a different aspect ratio
  (`Sprites::Fit`, default `Cover`).
- `setMirrored`: a horizontal flip, as a front camera preview wants.
- `setRenderMode`:
  - `OnFrameArrival` (the default) renders as soon as a frame reaches the
    main thread, so it is on screen at the next refresh. `update()` and
    `drawOverlay` run once per camera frame.
  - `Continuous` renders every display refresh; a frame waits up to one
    refresh before it is drawn, and overlays animate at display rate.
- `setUploadMode`: `Auto` (the default) wraps the camera's native buffer as a
  texture without a copy where the platform allows it (macOS), and otherwise
  uploads the frame from the CPU. `ZeroCopy` and `Copy` force one path.

The CPU path draws BGRA8 and NV12 frames, and turns the image by the frame's
`rotationDegrees`. `CameraView::computeImageArea` gives the same rect for a
texture size, fit and rotation without a view.
