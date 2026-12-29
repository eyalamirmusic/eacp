#pragma once

#include "Audio.h"

#include <eacp/Core/Threads/Async.h>
#include <eacp/Core/Utils/FilePath.h>

#include <optional>

namespace eacp::Graphics
{
class View;
}

namespace eacp::Video
{

enum class CaptureMode
{
    // Off-screen and permission-free; an embedded WebView comes out blank.
    Snapshot,

    // The whole on-screen host window; needs Screen Recording permission on macOS.
    Screen,

    // GPU content only; start() fails for a view without it.
    GpuDirect,
};

bool hasScreenCapturePermission();

// onResult runs on the main thread. A first-time grant on macOS reports false
// until the app is relaunched.
void requestScreenCapturePermission(std::function<void(bool)> onResult);

struct RecordingOptions
{
    CaptureMode mode = CaptureMode::Snapshot;

    // Pixels per point; 0 uses the view's backing scale.
    float scale = 0.0f;

    // 0 captures at the display's refresh rate.
    int fps = 60;

    // Bits per second; 0 picks a size-based default.
    int bitrate = 0;

    // Set to record sound pushed with pushAudio().
    std::optional<AudioSpec> audio;
};

// start(), capture and stop() run on the main thread.
class VideoRecorder
{
public:
    VideoRecorder();
    ~VideoRecorder();

    // Overwrites `path`. Also returns false until the previous stop() resolves.
    bool start(Graphics::View& view,
               const FilePath& path,
               const RecordingOptions& options = {});

    // Safe to call from the audio thread.
    void pushAudio(const AudioBuffer& buffer) noexcept;

    // Resolves on the main thread once the file is written; keep this
    // VideoRecorder alive until then.
    Threads::Async<void> stop();

    bool isRecording() const;

    int droppedAudioFrames() const;

    // GpuDirect frames captured but missing from the file after a GPU or writer
    // error. Final once stop() resolves.
    int lostFrames() const;

private:
    struct Native;
    Pimpl<Native> impl;
};

} // namespace eacp::Video
