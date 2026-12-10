#include "Recording.h"

#include <eacp/Core/App/App.h>
#include <eacp/Core/Utils/Environment.h>
#include <eacp/Core/Utils/Logging.h>

namespace eacp::Gallery
{
namespace
{
std::string_view captureModeName(Video::CaptureMode mode)
{
    switch (mode)
    {
        case Video::CaptureMode::Screen:
            return "screen";
        case Video::CaptureMode::GpuDirect:
            return "GpuDirect";
        default:
            return "snapshot";
    }
}
} // namespace

FilePath recordingPath(std::string_view fileName)
{
    auto dir = FilePath::downloadsDirectory();

    if (dir.empty())
        dir = FilePath::tempDirectory();

    return dir / fileName;
}

Video::CaptureMode captureModeFromEnvironment()
{
    return getEnvValue("EACP_CAPTURE") == "screen" ? Video::CaptureMode::Screen
                                                   : Video::CaptureMode::Snapshot;
}

TimedRecording::TimedRecording(Graphics::View& viewToRecord,
                               TimedRecordingOptions optionsToUse)
    : view(viewToRecord)
    , options(std::move(optionsToUse))
    , path(recordingPath(options.fileName))
{
}

void TimedRecording::tick(double now)
{
    if (state == State::Waiting && now > options.startAfter)
        start(now);
    else if (state == State::Recording && now - startTime >= options.length)
        stop();
}

void TimedRecording::start(double now)
{
    if (!recorder.start(view, path, options.recording))
    {
        LOG("recording start FAILED");
        state = State::Finishing;
        Apps::quit(1);
        return;
    }

    state = State::Recording;
    startTime = now;

    LOG(captureModeName(options.recording.mode),
        options.recording.audio ? " capture + audio -> " : " capture -> ",
        path.str());
}

void TimedRecording::stop()
{
    state = State::Finishing;

    recorder.stop().then(
        [this]
        {
            LOG("recording finished: ", path.str());
            onFinished();
            Apps::quit();
        });
}
} // namespace eacp::Gallery
