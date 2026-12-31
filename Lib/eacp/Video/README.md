# Video

`eacp-video` records a `View` to an H.264 file and decodes video files back
into frames for drawing.

On Linux recording, in the `Snapshot` mode alone, and decoding need OpenH264
installed: see "Encoding on Linux" and "Decoding on Linux".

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
real-time heavy GPU content. A view with a WebView in it wants `Screen`. On
Linux it captures the view's own content without its subviews, so record a
`UI::ComponentHost` or another `GPUView`.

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
and Linux `start()` fails outside those.

## Encoder

`Encoder` is the per-platform writer behind the recorder (AVFoundation on
Apple, Media Foundation on Windows, OpenH264 and vo-aacenc on Linux). An offline
producer that needs every frame in the file calls `waitUntilReady()` before each
`appendImage()`, since a frame offered while the encoder is busy is dropped.
`appendAudio()` waits instead of dropping.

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

`finish()` waits for the accepted frames as long as the writer goes on taking
them. A writer that takes nothing for ten seconds is given up on, and the frames
left are counted as lost.

### Transparent movies

`VideoSpec::codec` is H.264 unless set. `VideoCodec::HevcWithAlpha` keeps each
frame's transparency, in a `.mov` file:

```cpp
if (Video::canEncode(Video::VideoCodec::HevcWithAlpha))
    spec.video.codec = Video::VideoCodec::HevcWithAlpha;
```

`canEncode()` is true for it on Apple systems with the encoder, and false on
Windows and Linux. `begin()` returns false and logs why when the system or the
file type cannot hold the codec. For H.264, `canEncode()` is false only on a Linux
machine without a working OpenH264.

The movie stores premultiplied colour, tagged as BT.709. `appendImage()` takes the usual straight
RGBA `Image` and converts it; `captureNativeContent()` passes on what the view
draws, which therefore has to be premultiplied: clear to transparent black, and
blend with `BlendMode::AlphaBlendOntoTransparent` rather than `AlphaBlend`.

### Encoding on Linux

- `begin()` returns false, logs why and leaves an existing file alone where
  OpenH264 is missing. Finding it: `Docs/Linux.md`, "H.264 encoding and
  decoding".
- One worker thread encodes, muxes and writes, behind a queue of four pictures
  and a second of sound. Pictures dropped because the queue was full are counted
  in the log when the recording ends.
- The movie starts at its earliest sample. A picture that is not later than the
  one before it is dropped.
- A sound block is heard at the time it was given: silence fills a gap, and
  frames that overlap the block before are cut. Times within 10 ms of where the
  last block ended count as continuous.
- The tracks are interleaved by time. One that runs more than a second ahead is
  written without waiting for the other.
- An encoder or disk failure is logged and ends the recording: the encoder takes
  nothing more, and `finish()` rejects. `VideoRecorder::stop()` resolves all the
  same.
- A failed recording, or an encoder destroyed before `finish()`, leaves an
  unplayable file behind.

## Decoding

- `Decoder` decodes one video track in presentation order, synchronously and
  without timing or policy: AVFoundation on Apple, Media Foundation on Windows,
  OpenH264 on Linux.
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
BGRA8 or NV12 (Windows and Linux). `toImage()` copies one into an `Image`, for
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

### Decoding on Linux

- `open()` returns false and logs why where OpenH264 is missing, and for a stream
  it cannot decode correctly.
- MP4 and QuickTime files with H.264 in the Baseline, Main or High profile, up to
  4096x2304: progressive, 8-bit 4:2:0, CAVLC or CABAC. Not HEVC, interlaced,
  10-bit, 4:2:2, 4:4:4, monochrome or lossless video, nor fragmented files.
- No B-frames, which rules out most films and clips made for the web: OpenH264
  gives wrong pixels for them without reporting an error. `open()` refuses a
  movie whose samples are not in presentation order. B-frames in one that keeps
  that order end the stream where the first of them comes.
- Movies that `VideoRecorder` and `makeEncoder()` wrote on Linux have none.
- The file has to start with an IDR picture. An accurate seek decodes from the IDR
  picture before the time asked for, so it takes longer the further apart those
  are.
- A damaged picture ends the stream: the pictures shown before it come out, then
  `nextFrame()` returns false. A seek past the damage carries on.
- Frames are NV12 on the CPU. The matrix and range come from the stream, else the
  container. BT.2020 is treated as BT.709.

### Seeking on Apple

After a seek the first frame is stamped with the seek time rather than its own
start; its pixels are the right ones.

## MP4 demuxing

`Mp4Demuxer` parses the sample tables of an MP4/ISOBMFF video track (byte
ranges, timestamps, keyframes) without touching the bitstream, plus the track's
rotation and colour and a summary of the audio track.

Presentation times follow an edit list that delays the track or picks one part of
it. Samples before zero or from `Mp4TrackInfo::presentationEnd` on are listed,
since others may need them to decode, but are not shown.
`Mp4TrackInfo::unsupportedFeature` names what the samples do not reflect: a track
cut into several parts or played at another rate, or several sample descriptions.
Fragmented files are not supported.

## MP4 muxing

`Mp4Muxer` writes encoded H.264, and optionally AAC-LC, to an `.mp4` or a
QuickTime file (chosen by the path extension). It encodes nothing itself.

```cpp
auto muxer = Video::Mp4Muxer {};
muxer.open(path, {.video = {.width = 1280, .height = 720}});
muxer.appendVideo(annexBAccessUnit, presentationTime, duration);
// ...
auto written = muxer.finish();
```

- Video arrives as Annex B access units in presentation order; B-frames are not
  supported. IDR access units become keyframes, and the first picture must be
  one. SPS and PPS come with it, or in earlier calls of their own.
- Audio arrives as raw AAC frames, without ADTS headers. An AAC encoder's output
  starts with its own delay: pass that as `Mp4AudioTrackSpec::primingFrames` and
  an edit list skips it, so the first AAC frame's time is where the first PCM
  frame is heard.
- Times count from the start of the movie, in the track's timescale units, and
  rise from sample to sample. A sample lasts until the next one starts, so the
  duration passed in only counts for the last. A track that starts later than
  zero gets an edit list.
- Samples go to disk as they arrive, in the order they arrive: append audio and
  video alternately to keep them interleaved, or go through `MovieInterleaver`,
  which merges two tracks that arrive unevenly.
- A sample with a time or parameter set that does not fit is rejected with
  `false` and the file stays usable. After a failed write every later call,
  `finish()` included, returns `false`.
- A file abandoned before `finish()` stays on disk and is not playable.

## Synthetic clips

`writeSyntheticClip()` encodes a test clip: each frame a flat
`syntheticFrameColor(index)` field with a pale bar sweeping across the middle
third, so the corners stay a known colour after H.264. `cachedSyntheticClip()`
keeps one in the cache directory, for samples, benchmarks and tests that need
heavy content without a media file in the repository.
