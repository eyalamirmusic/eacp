#include "VideoRecorder.h"

#include "AudioRing.h"
#include "Encoder.h"
#include "ScreenCapture.h"

#include <eacp/Core/Threads/Thread.h>
#include <eacp/Core/Utils/Time.h>
#include <eacp/Graphics/Helpers/DisplayLink.h>
#include <eacp/Graphics/View/View.h>

#include <atomic>
#include <memory>

namespace eacp::Video
{
namespace
{
int roundDownToEven(int value)
{
    return value & ~1;
}

double nowSeconds()
{
    return Time::Instant::now().secondsSinceClockEpoch();
}

int ringCapacityFor(const AudioSpec& spec)
{
    return spec.sampleRate;
}

int drainBlockFrames(const AudioSpec& spec)
{
    return spec.sampleRate / 50;
}
} // namespace

struct VideoRecorder::Native
{
    double elapsed() const { return nowSeconds() - startSeconds; }

    bool paceAllows(double time)
    {
        if (frameInterval <= 0.0)
            return true;

        if (time < nextCapture)
            return false;

        nextCapture += frameInterval;
        if (nextCapture <= time)
            nextCapture = time + frameInterval;

        return true;
    }

    void captureGpuDirectFrame(Threads::FrameTime frameTime)
    {
        if (!recording || !paceAllows(frameTime.time))
            return;

        encoder->appendNativeContent(*view, scale, elapsed());
    }

    void captureFrame(Threads::FrameTime frameTime)
    {
        if (!recording || !paceAllows(frameTime.time))
            return;

        auto image = view->renderToImage(scale);
        if (!image.isValid() || image.width() < width || image.height() < height)
            return;

        encoder->appendImage(image, elapsed());
    }

    EncoderSpec specFor(const RecordingOptions& options) const
    {
        auto spec = EncoderSpec {};
        spec.video.width = width;
        spec.video.height = height;
        spec.video.fps = options.fps > 0 ? options.fps : 60;
        spec.video.bitrate =
            options.bitrate > 0 ? options.bitrate : width * height * 8;
        spec.audio = options.audio;
        return spec;
    }

    bool probeSize(Graphics::View& viewToUse, const RecordingOptions& options)
    {
        view = &viewToUse;
        scale = options.scale;

        auto probe = viewToUse.renderToImage(options.scale);
        width = roundDownToEven(probe.width());
        height = roundDownToEven(probe.height());

        return width > 0 && height > 0;
    }

    void startDisplayLink(const RecordingOptions& options,
                          const Threads::DisplayLink::FrameCallback& capture)
    {
        frameInterval = options.fps > 0 ? 1.0 / options.fps : 0.0;
        nextCapture = 0.0;
        startSeconds = nowSeconds();
        recording = true;
        link = makeOwned<Threads::DisplayLink>(capture);
    }

    bool startSnapshot(Graphics::View& viewToUse,
                       const FilePath& path,
                       const RecordingOptions& options)
    {
        if (!probeSize(viewToUse, options)
            || !encoder->begin(path, specFor(options)))
            return false;

        auto* native = this;
        startDisplayLink(options,
                         [native](Threads::FrameTime time)
                         { native->captureFrame(time); });

        return true;
    }

    bool startGpuDirect(Graphics::View& viewToUse,
                        const FilePath& path,
                        const RecordingOptions& options)
    {
        if (!probeSize(viewToUse, options))
            return false;

        if (!encoder->canCaptureNativeContent(viewToUse, scale, width, height))
            return false;

        if (!encoder->begin(path, specFor(options)))
            return false;

        auto* native = this;
        startDisplayLink(options,
                         [native](Threads::FrameTime time)
                         { native->captureGpuDirectFrame(time); });

        return true;
    }

    bool startScreen(Graphics::View& viewToUse,
                     const FilePath& path,
                     const RecordingOptions& options)
    {
        screen = makeScreenCapture();
        recording = true;

        if (!screen->start(viewToUse, path, options, *encoder))
        {
            recording = false;
            return false;
        }

        return true;
    }

    void startAudio(const AudioSpec& spec)
    {
        audioSpec = spec;
        audioAnchor.store(-1.0, std::memory_order_relaxed);
        audioRing.prepare(spec.numChannels, ringCapacityFor(spec));

        audioRunning = true;
        audioThread.start(
            [this]
            {
                while (audioRunning.load(std::memory_order_relaxed))
                {
                    appendReadyAudio();
                    Time::sleepMS(5);
                }
            });
    }

    void stopAudio()
    {
        if (!audioThread.isJoinable())
            return;

        audioRunning = false;
        audioThread.join();

        appendReadyAudio();
        audioSpec.reset();
    }

    void appendReadyAudio()
    {
        auto anchor = audioAnchor.load(std::memory_order_acquire);

        if (anchor < 0.0 || !audioSpec || !encoder->acceptsAudio())
            return;

        for (;;)
        {
            auto frameIndex = audioRing.framesRead();
            auto block = audioRing.read(drainBlockFrames(*audioSpec));

            if (!block.isValid())
                return;

            encoder->appendAudio(block,
                                 audioTimeFor(frameIndex, anchor, *audioSpec));
        }
    }

    CaptureMode mode = CaptureMode::Snapshot;
    OwningPointer<Encoder> encoder = makeEncoder();
    OwningPointer<ScreenCapture> screen;
    std::atomic<bool> recording {false};

    // Shared with stop()'s continuation, which can outlive the recorder.
    std::shared_ptr<std::atomic<bool>> finalizing =
        std::make_shared<std::atomic<bool>>(false);
    double startSeconds = 0.0;

    Graphics::View* view = nullptr;
    float scale = 0.0f;
    int width = 0;
    int height = 0;
    double frameInterval = 0.0;
    double nextCapture = 0.0;
    OwningPointer<Threads::DisplayLink> link;

    // Written by the audio thread, read by the drain.
    std::optional<AudioSpec> audioSpec;
    AudioRing audioRing;
    std::atomic<double> audioAnchor {-1.0};
    std::atomic<bool> audioRunning {false};
    Threads::Thread audioThread {{.name = "Recorder Audio"}};
};

VideoRecorder::VideoRecorder() = default;

VideoRecorder::~VideoRecorder()
{
    impl->recording = false;
    impl->stopAudio();
}

bool VideoRecorder::isRecording() const
{
    return impl->recording;
}

int VideoRecorder::droppedAudioFrames() const
{
    return impl->audioRing.droppedFrames();
}

int VideoRecorder::lostFrames() const
{
    return impl->encoder->lostFrames();
}

bool VideoRecorder::start(Graphics::View& view,
                          const FilePath& path,
                          const RecordingOptions& options)
{
    if (impl->recording || *impl->finalizing)
        return false;

    impl->mode = options.mode;
    impl->startSeconds = nowSeconds();

    auto started = [&]
    {
        if (options.mode == CaptureMode::Screen)
            return impl->startScreen(view, path, options);

        if (options.mode == CaptureMode::GpuDirect)
            return impl->startGpuDirect(view, path, options);

        return impl->startSnapshot(view, path, options);
    }();

    if (started && options.audio)
        impl->startAudio(*options.audio);

    return started;
}

void VideoRecorder::pushAudio(const AudioBuffer& buffer) noexcept
{
    if (!impl->audioRunning.load(std::memory_order_relaxed))
        return;

    if (impl->audioAnchor.load(std::memory_order_relaxed) < 0.0)
        impl->audioAnchor.store(impl->elapsed(), std::memory_order_release);

    impl->audioRing.write(buffer);
}

Threads::Async<void> VideoRecorder::stop()
{
    if (!impl->recording)
    {
        auto promise = Threads::AsyncPromise<void> {};
        promise.resolve();
        return promise.get();
    }

    impl->recording = false;
    *impl->finalizing = true;

    // Before encoder->finish() and screen->stop().
    impl->stopAudio();

    auto finished = [this]
    {
        if (impl->mode == CaptureMode::Screen)
            return impl->screen->stop();

        impl->link = nullptr;
        return impl->encoder->finish();
    }();

    auto promise = Threads::AsyncPromise<void> {};
    auto settle = [finalizing = impl->finalizing, promise]
    {
        *finalizing = false;
        promise.resolve();
    };

    finished.then(settle, [settle](const std::string&) { settle(); });

    return promise.get();
}

} // namespace eacp::Video
