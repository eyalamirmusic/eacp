#include "Common.h"

#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Utils/File.h>
#include <eacp/Core/Utils/TemporaryFile.h>
#include <eacp/UI/UI.h>
#include <eacp/Video/VideoRecorder.h>

using namespace nano;

namespace UnsupportedVideoTests
{
using namespace eacp;

auto tRecorderRefuses =
    test("UnsupportedVideo/recorderRefusesScreenAndGpuDirect") = []
{
    auto host = UI::ComponentHost {};
    host.setBounds({0.f, 0.f, 64.f, 64.f});

    auto file = TemporaryFile {".mp4"};
    auto recorder = Video::VideoRecorder {};

    for (auto mode: {Video::CaptureMode::Screen, Video::CaptureMode::GpuDirect})
    {
        auto options = Video::RecordingOptions {};
        options.mode = mode;
        options.scale = 1.f;
        options.audio = Video::AudioSpec {};

        check(!recorder.start(host, file.path(), options));
        check(!recorder.isRecording());
        recorder.stop().waitFor(Time::MS {5000});
    }

    check(!File {file.path()}.exists());
};

auto tScreenPermission = test("UnsupportedVideo/screenPermissionIsRefused") = []
{
    check(!Video::hasScreenCapturePermission());

    auto answered = false;
    auto granted = true;

    Video::requestScreenCapturePermission(
        [&](bool result)
        {
            answered = true;
            granted = result;
        });

    Threads::runEventLoopUntil([&] { return answered; }, Time::MS {5000});
    check(answered);
    check(!granted);
};
} // namespace UnsupportedVideoTests
