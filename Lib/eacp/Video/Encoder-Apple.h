#pragma once

#import <AVFoundation/AVFoundation.h>

#include "Encoder.h"

#include <eacp/Core/ObjC/CFRef.h>
#include <eacp/Core/ObjC/ObjC.h>
#include <eacp/Core/Threads/Mutex.h>

#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <optional>

namespace eacp::Video
{

struct WriterPatience
{
    // How long a writer may take nothing, once finish() was called, before the
    // frames left are counted as lost.
    Time::MS whenFinishing {10000};

    // Any thread. Lets a test keep the writer busy.
    std::function<bool()> allowsVideo = [] { return true; };
};

// One file being written. Its captures in flight share it, so it can outlive the
// encoder that began it.
class AppleMovie : public std::enable_shared_from_this<AppleMovie>
{
public:
    explicit AppleMovie(const WriterPatience& patienceToUse);
    ~AppleMovie();

    AppleMovie(const AppleMovie&) = delete;
    AppleMovie& operator=(const AppleMovie&) = delete;

    bool begin(const FilePath& path, const EncoderSpec& spec);

    void append(CVPixelBufferRef buffer, CMTime pts);
    void appendImage(const Graphics::Image& image, double ptsSeconds);
    void appendAudio(const AudioBuffer& buffer, double ptsSeconds);
    bool acceptsAudio() const;
    void waitUntilReady(Time::MS timeout);

    // Main thread. Returns before the GPU is done; Busy with
    // maximumCapturesInFlight still unwritten.
    CaptureResult
        captureNativeContent(Graphics::View& view, float scale, double ptsSeconds);

    static constexpr auto maximumCapturesInFlight = 3;

    int lostFrames() const { return lostFrameCount; }

    // Main thread. The file is completed even if the encoder goes first.
    Threads::Async<void> finish();

    // Drops the captures in flight, unless finish() was called.
    void abandon();

private:
    enum class CaptureState
    {
        Rendering,
        Drawn,
        Failed
    };

    struct Capture
    {
        CFRef<CVPixelBufferRef> buffer;
        CMTime pts = kCMTimeInvalid;
        CaptureState state = CaptureState::Rendering;
    };

    using CapturePtr = std::shared_ptr<Capture>;

    enum class WriteResult
    {
        Written,
        NotReady,
        Refused
    };

    bool isWriting() const;
    bool isReadyForVideo() const;
    bool hasRoomForCapture() const;

    // Returns early once the writer stops writing.
    void waitForInput(AVAssetWriterInput* in, Time::MS timeout) const;

    CapturePtr startCapture(double ptsSeconds);
    void removeCapture(const CapturePtr& capture);
    void captureCompleted(const CapturePtr& capture, bool succeeded);

    void scheduleWrites();
    void retryWritesLater();
    void writeCompletedCaptures();
    CapturePtr firstCompletedCapture() const;
    WriteResult writeCapture(const Capture& capture);
    WriteResult write(CVPixelBufferRef buffer, CMTime pts);
    bool hasGivenUpOnWriter();
    bool isAbandoned() const;
    bool isReadyToClose() const;
    void finishAudio();
    void close();
    void countFramesOfFailedFile();

    void startSessionIfNeeded(CMTime pts);
    void extendSessionEnd(CMTime end);
    void endSession();

    ObjC::Ptr<AVAssetWriter> writer;
    ObjC::Ptr<AVAssetWriterInput> input;
    ObjC::Ptr<AVAssetWriterInputPixelBufferAdaptor> adaptor;
    CFRef<CVPixelBufferPoolRef> pool;
    int width = 0;
    int height = 0;
    bool keepsAlpha = false;

    WriterPatience patience;

    // Every capture is appended, and the file closed, on this serial queue, which
    // alone uses the four below it.
    dispatch_queue_t writeQueue;
    bool closed = false;
    bool retryIsPending = false;
    int writtenFrames = 0;
    std::optional<Time::Deadline> givingUpOnWriter;

    std::atomic<int> lostFrameCount {0};

    // In capture order; one leaves once it has been appended or dropped.
    mutable Threads::Mutex captureMutex;
    std::deque<CapturePtr> captures;
    bool abandoned = false;

    std::atomic<bool> finishing {false};
    Threads::AsyncPromise<void> finished;

    // Held around every use of the video input's append and markAsFinished.
    Threads::Mutex videoMutex;
    bool videoFinished = false;

    // Held for the whole of appendAudio().
    mutable Threads::Mutex audioMutex;
    ObjC::Ptr<AVAssetWriterInput> audioInput;
    CFRef<CMFormatDescriptionRef> audioFormat;
    AudioSpec audioSpec;
    Vector<float> interleaved;

    // Taken last, inside either of the two above.
    Threads::Mutex sessionMutex;
    bool sessionStarted = false;
    CMTime sessionEnd = kCMTimeInvalid;
    CMTime frameDuration = kCMTimeInvalid;
};

struct AppleEncoder final : Encoder
{
    ~AppleEncoder() override;

    bool begin(const FilePath& path, const EncoderSpec& spec) override;
    void appendImage(const Graphics::Image& image, double ptsSeconds) override;
    void appendAudio(const AudioBuffer& buffer, double ptsSeconds) override;
    bool acceptsAudio() const override;
    void waitUntilReady(Time::MS timeout) override;
    bool canCaptureNativeContent(Graphics::View& view,
                                 float scale,
                                 int probeWidth,
                                 int probeHeight) override;
    CaptureResult
        captureNativeContent(Graphics::View& view, float scale, double pts) override;
    int lostFrames() const override;
    Threads::Async<void> finish() override;

    void append(CVPixelBufferRef buffer, CMTime pts);

    // Used by the next begin().
    WriterPatience patience;

private:
    std::shared_ptr<AppleMovie> currentMovie() const;

    mutable Threads::Mutex movieMutex;
    std::shared_ptr<AppleMovie> movie;
};

} // namespace eacp::Video
