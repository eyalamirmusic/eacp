# Video

`eacp-video` records a `View` to an H.264 file and decodes video files back
into frames for drawing.

## Recording

`VideoRecorder` writes a `.mov` or `.mp4` (chosen by the path extension),
optionally with an AAC audio track the app pushes in.

```cpp
auto recorder = Video::VideoRecorder {};
recorder.start(view, path, {.mode = Video::CaptureMode::Snapshot});
// ...
recorder.stop().then([] { /* file is complete */ });
```

`start()`, the per-frame capture and `stop()` run on the main thread. Keep the
recorder alive until the `Async` from `stop()` resolves; `start()` returns false
until then.

### Capture modes

| Mode        | Captures                                   | Needs                                  |
|-------------|--------------------------------------------|----------------------------------------|
| `Snapshot`  | Paint, layers and GPU content, off-screen  | Nothing; an embedded WebView is blank  |
| `Screen`    | The whole host window, title bar included  | The window on-screen; on macOS, Screen Recording permission |
| `GpuDirect` | GPU content only, without a CPU read-back  | A view with native GPU content         |

`Snapshot` re-composites every frame on the CPU, so it is not meant for
real-time heavy GPU content. A view with a WebView in it wants `Screen`.

`Screen` uses ScreenCaptureKit on macOS and Windows.Graphics.Capture on
Windows, and can fail for reasons outside the app's control, so keep another
mode to fall back to. On Windows it records at the window's own pixel size and
ignores `RecordingOptions::scale`.

`GpuDirect` is Apple-only; elsewhere `start()` fails and `Snapshot` is the
fallback. A capture commits its GPU work and returns without waiting for it; the
frame is written off the main thread, in capture order and with the time it was
captured at. Up to three frames may be unwritten at once: while the GPU or the
encoder is further behind than that, frames are skipped rather than waited for,
and a frame whose GPU work fails is skipped alone and counted in `lostFrames()`.
`stop()` resolves once every frame captured before it is in the file.

The view has to outlive the recording, up to `stop()`. It may go before the
`Async` resolves.

### Permission

`hasScreenCapturePermission()` is always true on Windows. On macOS it cannot
tell "never asked" from "refused". `requestScreenCapturePermission()` shows
the system prompt once per app; after that only System Settings changes the
answer. A first-time grant applies from the next launch, so the callback
reports false until the app is relaunched.

### Frame rate

`RecordingOptions::fps` caps the capture rate: frames arriving faster are
dropped. Timestamps follow real elapsed time, so playback speed stays correct.

### Audio

Set `RecordingOptions::audio` and call `pushAudio()` from the audio thread with
planar float blocks. eacp has no audio source of its own. Blocks go through a
lock-free ring; a block that does not fit is dropped whole and counted in
`droppedAudioFrames()`.

Every mode lays frames on one timeline starting when `start()` returns, and the
audio is anchored to the same timeline and then advanced by sample count.
`AudioSpec::latencyFrames` delays the audio track to cover the output device's
latency and the capture path's own delay; measure it once per capture path
(`Apps/Video/RecordWithAudio` records a sound on a visible event so the gap can
be read off the file).

Portable audio specs are 44100 or 48000 Hz with one or two channels; on Windows
`start()` fails outside those.

## Encoder

`Encoder` is the per-platform writer behind the recorder (AVFoundation on
Apple, Media Foundation on Windows). An offline producer that needs every frame
in the file calls `waitUntilReady()` before each `appendImage()`, since a frame
offered while the encoder is busy is dropped. `appendAudio()` waits instead of
dropping.

`captureNativeContent()` captures GPU content without a read-back. `Accepted`
means the frame will be in the file unless the GPU or the writer fails, and then
`lostFrames()` counts it. `Busy` means nothing was drawn and the same frame can be
captured later; `Unavailable` that native capture will not work.
`appendNativeContent()` returns false for both, so an offline producer uses
`captureNativeContent()`:

```cpp
auto result = encoder.captureNativeContent(view, scale, pts);

while (result == Video::CaptureResult::Busy)
{
    encoder.waitUntilReady(Time::MS {10});
    result = encoder.captureNativeContent(view, scale, pts);
}
```

### Transparent movies

`VideoSpec::codec` is H.264 unless set. `VideoCodec::HevcWithAlpha` keeps each
frame's transparency, in a `.mov` file:

```cpp
if (Video::canEncode(Video::VideoCodec::HevcWithAlpha))
    spec.video.codec = Video::VideoCodec::HevcWithAlpha;
```

`canEncode()` is true for it on Apple systems with the encoder, and false on
Windows. `begin()` returns false and logs why when the system or the file type
cannot hold the codec.

The movie stores premultiplied colour, tagged as BT.709. `appendImage()` takes the usual straight
RGBA `Image` and converts it; `captureNativeContent()` passes on what the view
draws, which therefore has to be premultiplied: clear to transparent black, and
blend with `BlendMode::AlphaBlendOntoTransparent` rather than `AlphaBlend`.

`finish()` waits for the accepted frames as long as the writer goes on taking
them. A writer that takes nothing for ten seconds is given up on, and the frames
left are counted as lost.

## Decoding

- `Decoder` decodes one video track in presentation order, synchronously and
  without timing or policy: AVFoundation on Apple, Media Foundation on Windows.
- `FrameStream` runs a decoder ahead on its own thread into a bounded queue.
  The consumer asks for the frame that belongs at a time:

  ```cpp
  auto frame = stream.frameAt(myTime);
  ```

  so the same stream serves a media player (time from a clock), a game (time
  from the simulation) or an editor (time from a timeline). `frameAt()` only
  moves forwards; a backwards jump needs `seek()` first.
- `Player` is a playback clock over a `FrameStream`. It owns no timer: call
  `advance(delta)` once per rendered frame, or drive `setPosition()` from a
  timeline. Rates are forward-only.

```cpp
player.advance(frameTime.delta);
renderer.drawTexture(player.currentFrame(), ...);
```

### Frames

`VideoFrame` is reference counted and owns its pixels, so a renderer can hold
one for a pass while decoding carries on. A frame is either a platform buffer
the GPU can wrap without copying (a `CVPixelBuffer` on Apple) or CPU pixels in
BGRA8 or NV12 (Windows). `toImage()` copies one into an `Image`, for
thumbnails and tests.

NV12 frames carry their YCbCr matrix: read from the track when it says, else
BT.601 up to 576 lines and BT.709 above.

### Queue budget

`StreamOptions::queueDepth` frames are decoded ahead of the playhead, and
`maxQueueBytes` caps what they may cost: `open()` lowers the depth to fit, never
below one. Budget for one frame more than the depth, the one on screen. The
default keeps the full depth at 8K.

`FrameStream::stats()` reports `skipped` (decoded but passed over: rendering is
behind) and `starved` (asked for a frame not decoded yet: decoding is behind).

### Seeking on Apple

After a seek the first frame is stamped with the seek time rather than its own
start; its pixels are the right ones.

## MP4 demuxing

`Mp4Demuxer` parses the sample tables of an MP4/ISOBMFF video track (byte
ranges, timestamps, keyframes) without touching the bitstream, plus a summary
of the audio track. Edit lists and fragmented files are not supported.

## Synthetic clips

`writeSyntheticClip()` encodes a test clip: each frame a flat
`syntheticFrameColor(index)` field with a pale bar sweeping across the middle
third, so the corners stay a known colour after H.264. `cachedSyntheticClip()`
keeps one in the cache directory, for samples, benchmarks and tests that need
heavy content without a media file in the repository.
