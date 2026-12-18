# Camera

`eacp-camera` captures video from a camera. A `Cameras::Camera` drives one
device at a time; raw frames go to a frame callback, and the same device
feeds the display path (`CameraView`).

## Usage

1. Check `Camera::permissionStatus()`; capture needs `Granted`. If it is
   undecided, `Camera::requestPermission` asks the OS and reports the result
   on the main thread.
2. Pick a device from `Camera::devices()` (or leave `CameraConfig::deviceId`
   unset for the system default) and, optionally, a mode from
   `Camera::supportedFormats`.
3. Set the frame callback with `setFrameCallback`, before `start()`.
4. `start(config)` opens and configures the device and starts capture in the
   background, so it returns before the first frame. It returns false when the
   device cannot be opened or configured. Poll `isRunning()` or wait for the
   first frame.
5. `stop()` ends capture; the destructor stops too.

`CameraConfig`'s width, height and frame rate are requests: the backend picks
the closest mode the device supports. `discardLateFrames` drops frames the
consumer cannot keep up with.

## Frames

The frame callback runs on a background capture thread. Keep it short, and
marshal to the main thread (`Threads::callAsync`) for UI work.

A `CameraFrame` is a non-owning view over the platform buffer. `data()` and
`nativeBuffer()` are valid only for the duration of the callback; to keep a
frame, copy it out with `toImage` or retain the native buffer yourself.

- `BGRA8`: 4 bytes a pixel, rows `bytesPerRow()` apart (possibly padded).
- `NV12`: a luma plane, one byte a pixel, at `data()`, then `chromaPlane()`:
  `height / 2` rows of `width / 2` interleaved Cb,Cr pairs, the same
  `bytesPerRow()` apart. `yuvMatrix()` and `fullRangeYuv()` (0-255 levels
  rather than 16-235) say how to convert it to RGB. Android's camera delivers
  BT.601 full range.
- `rotationDegrees()` is the clockwise quarter turn that shows the frame
  upright. Apple and Windows rotate for you and report 0; Android frames
  arrive in sensor orientation.
- `toImage()` makes a tightly packed RGBA copy, top-left origin, not rotated;
  NV12 is converted on the CPU. The `toImage(Image&)` overload reuses the
  image's storage, so a per-frame loop that keeps one image does not allocate.

## The display path

`CameraView` claims `setFrameArrivedCallback` while attached: a pixel-free
notification on the capture thread after each frame is stored as the latest.
It can be reassigned while the camera runs, and has one consumer at a time.
It then pulls the frame one of two ways, both thread-safe and independent of
the frame callback:

- `acquireLatestPixelBuffer()` returns the latest native buffer
  (`CVPixelBufferRef` on Apple), retained, for zero-copy GPU upload. Hand it
  back to `releasePixelBuffer`.
- `copyLatestFrame(FramePixels&)` copies the latest frame, tightly packed,
  when it is newer than `out.sequence`, reusing `out`'s storage. Backends
  without a native buffer (Windows, Android) use this.

`nativeSession()` is the platform capture session (`AVCaptureSession*` on
Apple), null when not running.

## Platforms

- macOS and iOS: AVFoundation. macOS also lists external (USB) cameras on
  macOS 14 and later.
- Windows: WinRT `MediaCapture`. `devices()` may be called from any thread,
  including the main thread. `permissionStatus()` always reports `Granted`:
  the privacy setting is enforced when capture starts, so `start()` fails
  when access is denied. `supportedFormats` returns an empty list.
- Android: Camera2 NDK, NV12 frames. `permissionStatus()` reports `Denied`
  for anything not yet granted.
