#pragma once

#import <AVFoundation/AVFoundation.h>

#include "Encoder.h"

#include <eacp/Core/ObjC/CFRef.h>
#include <eacp/Core/ObjC/ObjC.h>
#include <eacp/Core/Threads/Mutex.h>

namespace eacp::Video
{

struct AppleEncoder final : Encoder
{
    bool begin(const FilePath& path, const EncoderSpec& spec) override;
    void appendImage(const Graphics::Image& image, double ptsSeconds) override;
    void appendAudio(const AudioBuffer& buffer, double ptsSeconds) override;
    bool acceptsAudio() const override;
    void waitUntilReady(Time::MS timeout) override;
    bool canCaptureNativeContent(Graphics::View& view,
                                 float scale,
                                 int probeWidth,
                                 int probeHeight) override;
    bool appendNativeContent(Graphics::View& view, float scale, double pts) override;
    Threads::Async<void> finish() override;

    bool valid() const;

    CVPixelBufferPoolRef pool() const;
    void append(CVPixelBufferRef buffer, CMTime pts);

    ObjC::Ptr<AVAssetWriter> writer;
    ObjC::Ptr<AVAssetWriterInput> input;
    ObjC::Ptr<AVAssetWriterInputPixelBufferAdaptor> adaptor;
    ObjC::Ptr<AVAssetWriterInput> audioInput;
    CFRef<CMFormatDescriptionRef> audioFormat;
    AudioSpec audioSpec;
    Vector<float> interleaved;
    int width = 0;
    int height = 0;

private:
    void startSessionIfNeeded(CMTime pts);

    void extendSessionEnd(CMTime end);
    void endSession();

    Threads::Mutex sessionMutex;
    bool sessionStarted = false;
    CMTime sessionEnd = kCMTimeInvalid;
    CMTime frameDuration = kCMTimeInvalid;

    // Held for the whole of appendAudio().
    mutable Threads::Mutex audioMutex;
};

} // namespace eacp::Video
