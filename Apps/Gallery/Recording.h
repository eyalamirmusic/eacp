#pragma once

#include <eacp/Core/Utils/FilePath.h>
#include <eacp/Video/VideoRecorder.h>

#include <functional>
#include <string>
#include <string_view>

namespace eacp::Gallery
{
// A stable path in the user's Downloads folder (the temp directory without
// one), so a recording is easy to find; the recorder overwrites the file, so
// only one per name ever accumulates.
FilePath recordingPath(std::string_view fileName);

// Screen when EACP_CAPTURE=screen, Snapshot otherwise.
Video::CaptureMode captureModeFromEnvironment();

struct TimedRecordingOptions
{
    std::string fileName = "eacp-recording.mp4";
    Video::RecordingOptions recording;
    double startAfter = 0.3;
    double length = 2.0;
};

// Records a view for a fixed stretch, then quits the app: starts once tick()
// is given a time past `startAfter`, stops `length` seconds later and quits
// when the file is written, logging each step. A start that fails quits too.
class TimedRecording
{
public:
    TimedRecording(Graphics::View& viewToRecord, TimedRecordingOptions optionsToUse);

    void tick(double now);

    Video::VideoRecorder recorder;

    // Runs once the file is written, just before the app quits.
    std::function<void()> onFinished = [] {};

private:
    enum class State
    {
        Waiting,
        Recording,
        Finishing
    };

    void start(double now);
    void stop();

    Graphics::View& view;
    TimedRecordingOptions options;
    FilePath path;
    State state = State::Waiting;
    double startTime = 0.0;
};
} // namespace eacp::Gallery
