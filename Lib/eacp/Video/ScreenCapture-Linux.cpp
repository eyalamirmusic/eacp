#include "ScreenCapture.h"

#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Utils/Logging.h>

namespace eacp::Video
{
namespace
{
struct LinuxUnavailableScreenCapture final : ScreenCapture
{
    bool start(Graphics::View&,
               const FilePath&,
               const RecordingOptions&,
               Encoder&) override
    {
        LOG("VideoRecorder: screen capture is not available on Linux");
        return false;
    }

    Threads::Async<void> stop() override
    {
        auto promise = Threads::AsyncPromise<void> {};
        promise.resolve();
        return promise.get();
    }
};
} // namespace

bool hasScreenCapturePermission()
{
    return false;
}

void requestScreenCapturePermission(std::function<void(bool)> onResult)
{
    Threads::callAsync(
        [onResult]
        {
            if (onResult)
                onResult(false);
        });
}

OwningPointer<ScreenCapture> makeScreenCapture()
{
    return makeOwned<LinuxUnavailableScreenCapture>();
}
} // namespace eacp::Video
