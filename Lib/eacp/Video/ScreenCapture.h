#pragma once

#include "VideoRecorder.h"

namespace eacp::Graphics
{
class View;
}

namespace eacp::Video
{

struct Encoder;

struct ScreenCapture
{
    virtual ~ScreenCapture() = default;

    // `encoder` must outlive this ScreenCapture.
    virtual bool start(Graphics::View& view,
                       const FilePath& path,
                       const RecordingOptions& options,
                       Encoder& encoder) = 0;

    // Resolves on the main thread once the file is written.
    virtual Threads::Async<void> stop() = 0;
};

OwningPointer<ScreenCapture> makeScreenCapture();

} // namespace eacp::Video
