#import <CoreVideo/CoreVideo.h>
#import <Metal/Metal.h>

#include "Common.h"

#include <eacp/Core/Apple/PixelBufferLock.h>
#include <eacp/Core/ObjC/ObjC.h>
#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Threads/Thread.h>
#include <eacp/Core/Utils/Format.h>
#include <eacp/Core/Utils/TemporaryFile.h>
#include <eacp/Core/Utils/Time.h>
#include <eacp/GPU/GPU.h>
#include <eacp/TestSupport/Gate.h>
#include <eacp/Video/Demux/Mp4Demuxer.h>
#include <eacp/Video/Encoder-Apple.h>
#include <eacp/Video/VideoRecorder.h>

#include <atomic>

using namespace nano;
using namespace eacp;
using namespace VideoTests;

namespace AsyncCaptureTests
{
namespace
{
constexpr auto pictureWidth = 128;
constexpr auto pictureHeight = 96;
constexpr auto bound = Video::AppleMovie::maximumCapturesInFlight;
constexpr auto settleTime = Time::MS {50};

const Graphics::Color palette[] = {Graphics::Color::red(),
                                   Graphics::Color::green(),
                                   Graphics::Color::blue(),
                                   Graphics::Color::white()};

Graphics::Color colorOf(int index)
{
    return palette[index % (int) std::size(palette)];
}

bool hasMetal()
{
    return GPU::Device::shared().isValid();
}

Video::EncoderSpec pictureSpec()
{
    auto spec = Video::EncoderSpec {};
    spec.video.width = pictureWidth;
    spec.video.height = pictureHeight;
    spec.video.bitrate = pictureWidth * pictureHeight * 16;
    spec.video.fps = 60;
    return spec;
}

template <typename Condition>
bool pumpUntil(Condition condition)
{
    auto deadline = Time::Deadline {threadTestBound};

    while (!condition())
    {
        if (deadline.expired())
            return false;

        Threads::runEventLoopFor(Time::MS {2});
    }

    return true;
}

// Paints each target on the CPU and leaves the test to say when it is done.
struct ManualView final : Graphics::View
{
    Graphics::NativeRenderResult renderNativeContentToTargetAsync(
        void* nativeTarget,
        float,
        const std::function<void(bool)>& done) override
    {
        if (result != Graphics::NativeRenderResult::Submitted)
            return result;

        fill((CVPixelBufferRef) nativeTarget, colorOf(pending.size()));
        pending.push_back(done);

        if (drawsAtOnce)
            done(true);

        return result;
    }

    void completeAll()
    {
        for (auto& done: pending)
            done(true);
    }

    static void fill(CVPixelBufferRef buffer, const Graphics::Color& color)
    {
        auto pixels = Apple::PixelBufferLock {buffer};
        auto* bytes = static_cast<std::uint8_t*>(pixels.baseAddress());
        auto stride = (int) CVPixelBufferGetBytesPerRow(buffer);

        for (auto y = 0; y < pictureHeight; ++y)
        {
            for (auto x = 0; x < pictureWidth; ++x)
            {
                auto* bgra = bytes + y * stride + x * 4;
                bgra[0] = (std::uint8_t) (color.b * 255.f);
                bgra[1] = (std::uint8_t) (color.g * 255.f);
                bgra[2] = (std::uint8_t) (color.r * 255.f);
                bgra[3] = 255;
            }
        }
    }

    Graphics::NativeRenderResult result = Graphics::NativeRenderResult::Submitted;
    bool drawsAtOnce = false;
    Vector<std::function<void(bool)>> pending;
};

// Keeps a writer from being ready for video. The movie shares `held` for as long
// as it exists.
struct WriterHold
{
    Video::WriterPatience patience(Time::MS whenFinishing = Time::MS {10000}) const
    {
        return {.whenFinishing = whenFinishing,
                .allowsVideo = [held = held] { return !*held; }};
    }

    void release() { *held = false; }
    bool movieIsGone() const { return held.use_count() == 1; }

    std::shared_ptr<std::atomic<bool>> held =
        std::make_shared<std::atomic<bool>>(true);
};

constexpr auto longBusyTime = Time::MS {600};
constexpr auto promptly = Time::MS {3000};
constexpr auto audioBlockFrames = 960;
constexpr auto audioBlockSeconds = 0.02;

struct AudioBlock
{
    AudioBlock()
    {
        for (auto index = 0; index < audioBlockFrames; ++index)
            samples[index] = 0.25f * std::sin((float) index * 0.05f);
    }

    Video::AudioBuffer buffer() const { return {channels, 2, audioBlockFrames}; }

    float samples[audioBlockFrames] {};
    const float* channels[2] = {samples, samples};
};

// Clears to the next palette colour each time it is rendered.
struct ColorView final : GPU::GPUView
{
    ColorView()
    {
        setBounds({0.f, 0.f, (float) pictureWidth, (float) pictureHeight});
    }

    void render(GPU::Frame& frame) override
    {
        onRender();
        frame.beginPass({colorOf(renders++)});
    }

    int renders = 0;
    Callback onRender = [] {};
};

// Holds back everything committed to the device's queue after it.
struct QueueHold
{
    QueueHold()
    {
        auto device = (__bridge id<MTLDevice>) GPU::Device::shared().nativeDevice();
        auto queue =
            (__bridge id<MTLCommandQueue>) GPU::Device::shared().nativeQueue();

        event.set((NSObject<MTLSharedEvent>*) [device newSharedEvent]);

        @autoreleasepool
        {
            auto buffer = [queue commandBuffer];
            [buffer encodeWaitForEvent:(id<MTLSharedEvent>) event.get() value:1];
            [buffer commit];
        }
    }

    ~QueueHold() { release(); }

    void release()
    {
        released = true;
        ((id<MTLSharedEvent>) event.get()).signaledValue = 1;
    }

    ObjC::Ptr<NSObject<MTLSharedEvent>> event;
    std::atomic<bool> released {false};
};

struct PictureBuffer
{
    PictureBuffer()
    {
        NSDictionary* attributes = @{
            (id) kCVPixelBufferMetalCompatibilityKey : @YES,
            (id) kCVPixelBufferIOSurfacePropertiesKey : @ {}
        };

        CVPixelBufferRef created = nullptr;
        CVPixelBufferCreate(nullptr,
                            pictureWidth,
                            pictureHeight,
                            kCVPixelFormatType_32BGRA,
                            (CFDictionaryRef) attributes,
                            &created);
        buffer.reset(created);
    }

    CFRef<CVPixelBufferRef> buffer;
};

struct Take
{
    explicit Take(const Video::WriterPatience& patience = {}, bool withAudio = false)
    {
        auto spec = pictureSpec();

        if (withAudio)
            spec.audio = Video::AudioSpec {};

        static_cast<Video::AppleEncoder&>(*encoder).patience = patience;
        started = encoder->begin(file.path(), spec);
    }

    bool capture(Graphics::View& view, double seconds)
    {
        return encoder->appendNativeContent(view, 1.f, seconds);
    }

    Video::CaptureResult captureResult(Graphics::View& view, double seconds)
    {
        return encoder->captureNativeContent(view, 1.f, seconds);
    }

    // As an offline renderer does it, without running the event loop.
    bool captureWaiting(Graphics::View& view, double seconds)
    {
        auto deadline = Time::Deadline {threadTestBound};
        auto result = captureResult(view, seconds);

        while (result == Video::CaptureResult::Busy && !deadline.expired())
        {
            encoder->waitUntilReady(Time::MS {10});
            result = captureResult(view, seconds);
        }

        return result == Video::CaptureResult::Accepted;
    }

    void appendAudio(double from, double to)
    {
        auto block = AudioBlock {};
        auto count = (int) std::lround((to - from) / audioBlockSeconds);

        for (auto index = 0; index < count; ++index)
            encoder->appendAudio(block.buffer(), from + index * audioBlockSeconds);
    }

    bool finishesPromptly()
    {
        auto elapsed = Time::Stopwatch {};
        encoder->finish().waitFor(threadTestBound);
        return elapsed.elapsedMilliseconds() < (double) promptly.count;
    }

    bool captureOnceThereIsRoom(Graphics::View& view, double seconds)
    {
        return pumpUntil([&] { return capture(view, seconds); });
    }

    DecodedClip finishAndDecode()
    {
        encoder->finish().waitFor(threadTestBound);
        return decodeClip(file.path());
    }

    TemporaryFile file {".mp4"};
    OwningPointer<Video::Encoder> encoder = Video::makeEncoder();
    bool started = false;
};

struct ExpectedFrame
{
    int color = 0;
    double seconds = 0.0;
};

void checkClip(const DecodedClip& clip, const Vector<ExpectedFrame>& expected)
{
    check(clip.opened);
    check(clip.frames.size() == expected.size(),
          Strings::format(
              "{} frames, expected {}", clip.frames.size(), expected.size()));

    if (clip.frames.size() != expected.size() || expected.empty())
        return;

    for (auto index = 0; index < expected.size(); ++index)
    {
        const auto& image = clip.frames[index];
        auto time = clip.times[index] - clip.times[0];
        auto wanted = expected[index].seconds - expected[0].seconds;

        check(colorsMatch(image.at(pictureWidth / 2, pictureHeight / 2),
                          colorOf(expected[index].color)),
              Strings::format("contents of frame {}", index));
        check(Maths::nearlyEqual(time, wanted, 0.004),
              Strings::format("frame {} at {}s, expected {}s", index, time, wanted));
    }
}

Video::RecordingOptions gpuDirectOptions()
{
    auto options = Video::RecordingOptions {};
    options.mode = Video::CaptureMode::GpuDirect;
    options.scale = 1.f;
    options.fps = 60;
    return options;
}
} // namespace

auto tKeepsCaptureOrder =
    test("AsyncCapture/completionsOutOfOrderAreWrittenInCaptureOrder") = []
{
    auto view = ManualView {};
    auto take = Take {};
    check(take.started);

    check(take.capture(view, 0.5));
    check(take.capture(view, 0.6));
    check(take.capture(view, 0.85));

    view.pending[2](true);
    view.pending[0](true);
    view.pending[1](true);

    check(take.captureOnceThereIsRoom(view, 1.1));
    view.pending[3](true);

    checkClip(take.finishAndDecode(), {{0, 0.5}, {1, 0.6}, {2, 0.85}, {3, 1.1}});
};

auto tFailureSkipsOneFrame = test("AsyncCapture/aFailedFrameIsSkippedAlone") = []
{
    auto view = ManualView {};
    auto take = Take {};

    check(take.capture(view, 0.0));
    check(take.capture(view, 0.1));
    check(take.capture(view, 0.2));

    view.pending[1](false);
    view.pending[2](true);
    view.pending[0](true);

    checkClip(take.finishAndDecode(), {{0, 0.0}, {2, 0.2}});
    check(take.encoder->lostFrames() == 1);
};

auto tBound = test("AsyncCapture/framesAreSkippedAtTheBound") = []
{
    auto view = ManualView {};
    auto take = Take {};

    for (auto index = 0; index < bound; ++index)
        check(take.capture(view, index * 0.1));

    check(!take.capture(view, 0.35));
    check(view.pending.size() == bound);

    view.pending[0](true);
    check(take.captureOnceThereIsRoom(view, 0.4));

    for (auto index = 1; index <= bound; ++index)
        view.pending[index](true);

    checkClip(take.finishAndDecode(), {{0, 0.0}, {1, 0.1}, {2, 0.2}, {3, 0.4}});
};

auto tRefusedCapture = test("AsyncCapture/aRefusedCaptureTakesNoPlace") = []
{
    auto view = ManualView {};
    auto take = Take {};

    using enum Graphics::NativeRenderResult;

    for (auto refusal: {Busy, Unavailable})
    {
        view.result = refusal;
        auto expected = refusal == Busy ? Video::CaptureResult::Busy
                                        : Video::CaptureResult::Unavailable;

        for (auto index = 0; index < bound * 2; ++index)
            check(take.captureResult(view, index * 0.1) == expected);
    }

    view.result = Submitted;
    check(take.capture(view, 1.0));
    check(take.capture(view, 1.1));
    view.pending[0](true);
    view.pending[1](true);

    checkClip(take.finishAndDecode(), {{0, 1.0}, {1, 1.1}});
};

auto tReturnsBeforeTheGPU = test("AsyncCapture/capturesReturnBeforeTheGPUIsDone") =
    []
{
    if (!hasMetal())
        return;

    auto view = ColorView {};
    auto take = Take {};
    auto hold = QueueHold {};

    for (auto index = 0; index < bound; ++index)
        check(take.capture(view, index * 0.1));

    check(!hold.released);
    check(view.renders == bound);

    Threads::runEventLoopFor(settleTime);
    check(!take.capture(view, 0.5), "nothing completes while the queue is held");
    check(view.renders == bound);

    hold.release();
    checkClip(take.finishAndDecode(), {{0, 0.0}, {1, 0.1}, {2, 0.2}});
};

auto tFinishKeepsTheEnd = test("AsyncCapture/finishKeepsTheFramesInFlight") = []
{
    if (!hasMetal())
        return;

    auto view = ColorView {};
    auto take = Take {};
    auto hold = QueueHold {};

    for (auto index = 0; index < bound; ++index)
        check(take.capture(view, index * 0.1));

    auto finished = take.encoder->finish();
    Threads::runEventLoopFor(settleTime);
    check(!finished.isReady());
    check(!take.capture(view, 0.5), "a finished movie takes no more frames");

    hold.release();
    finished.waitFor(threadTestBound);

    checkClip(decodeClip(take.file.path()), {{0, 0.0}, {1, 0.1}, {2, 0.2}});
};

auto tArenasAreNotReused =
    test("AsyncCapture/aFrameWaitsForTheOneWhoseArenasItReuses") = []
{
    if (!hasMetal())
        return;

    auto view = ColorView {};
    auto& target = static_cast<Graphics::View&>(view);
    auto completed = std::atomic<int> {0};
    auto count = [&completed](bool succeeded) { completed += succeeded ? 1 : 0; };

    using enum Graphics::NativeRenderResult;

    PictureBuffer pictures[GPU::StreamingBuffers::framesInFlight];
    auto spare = PictureBuffer {};
    auto hold = QueueHold {};

    for (auto& picture: pictures)
        check(target.renderNativeContentToTargetAsync(
                  picture.buffer.get(), 1.f, count)
              == Submitted);

    check(
        target.renderNativeContentToTargetAsync(spare.buffer.get(), 1.f, count)
        == Busy);

    auto releasedAtRender = false;
    view.onRender = [&] { releasedAtRender = hold.released; };

    auto releaser = Threads::Thread {{.name = "Queue Release"}};
    releaser.start(
        [&hold]
        {
            Time::sleep(settleTime);
            hold.release();
        });

    check(target.renderToImage(1.f).isValid());
    releaser.join();

    check(releasedAtRender);
    check(pumpUntil([&] { return completed == (int) std::size(pictures); }));
};

auto tViewDestroyed = test("AsyncCapture/theViewCanGoWithFramesInFlight") = []
{
    if (!hasMetal())
        return;

    auto view = makeOwned<ColorView>();
    auto take = Take {};
    auto hold = QueueHold {};

    for (auto index = 0; index < bound; ++index)
        check(take.capture(*view, index * 0.1));

    view = nullptr;
    hold.release();

    checkClip(take.finishAndDecode(), {{0, 0.0}, {1, 0.1}, {2, 0.2}});
};

auto tEncoderDestroyed = test("AsyncCapture/theEncoderCanGoWithFramesInFlight") = []
{
    if (!hasMetal())
        return;

    auto view = ColorView {};
    auto take = Take {};
    auto hold = QueueHold {};

    for (auto index = 0; index < bound; ++index)
        check(take.capture(view, index * 0.1));

    take.encoder = nullptr;
    hold.release();

    check(view.renderToImage(1.f).isValid());
    Threads::runEventLoopFor(settleTime);
};

auto tEncoderDestroyedFinishing =
    test("AsyncCapture/aFinishingMovieOutlivesItsEncoder") = []
{
    if (!hasMetal())
        return;

    auto view = ColorView {};
    auto take = Take {};
    auto hold = QueueHold {};

    for (auto index = 0; index < bound; ++index)
        check(take.capture(view, index * 0.1));

    auto finished = take.encoder->finish();
    take.encoder = nullptr;
    hold.release();
    finished.waitFor(threadTestBound);

    checkClip(decodeClip(take.file.path()), {{0, 0.0}, {1, 0.1}, {2, 0.2}});
};

auto tRecorderDestroyed =
    test("AsyncCapture/theRecorderCanGoWithFramesInFlight") = []
{
    if (!hasMetal())
        return;

    for (auto stopsFirst: {false, true})
    {
        auto file = TemporaryFile {".mp4"};
        auto view = makeOwned<ColorView>();
        auto recorder = makeOwned<Video::VideoRecorder>();
        check(recorder->start(*view, file.path(), gpuDirectOptions()));

        auto hold = QueueHold {};
        auto before = view->renders;
        check(pumpUntil([&] { return view->renders > before; }));

        auto finished = Threads::AsyncPromise<void> {}.get();

        if (stopsFirst)
            finished = recorder->stop();

        recorder = nullptr;
        view = nullptr;
        hold.release();

        if (!stopsFirst)
        {
            Threads::runEventLoopFor(settleTime);
            continue;
        }

        finished.waitFor(threadTestBound);

        auto clip = decodeClip(file.path());
        check(clip.opened);
        check(!clip.frames.empty());
    }
};

auto tRepeatedTakes = test("AsyncCapture/oneRecorderMakesManyTakes") = []
{
    if (!hasMetal())
        return;

    constexpr auto takes = 20;
    constexpr auto framesPerTake = 3;

    auto view = ColorView {};
    auto recorder = Video::VideoRecorder {};

    for (auto index = 0; index < takes; ++index)
    {
        auto file = TemporaryFile {".mp4"};
        check(recorder.start(view, file.path(), gpuDirectOptions()));

        auto before = view.renders;
        check(pumpUntil([&] { return view.renders >= before + framesPerTake; }));

        auto captured = view.renders - before;
        recorder.stop().waitFor(threadTestBound);
        auto clip = decodeClip(file.path());

        check(clip.frames.size() == captured,
              Strings::format("take {}: {} frames written, {} captured",
                              index,
                              clip.frames.size(),
                              captured));
        check(recorder.lostFrames() == 0);
    }
};

auto tBusyWriter = test("AsyncCapture/aBusyWriterLosesNoAcceptedFrame") = []
{
    for (auto withAudio: {false, true})
    {
        auto view = ManualView {};
        auto hold = WriterHold {};
        auto take = Take {hold.patience(), withAudio};
        check(take.started);

        for (auto index = 0; index < bound; ++index)
            check(take.capture(view, index * 0.1));

        view.completeAll();

        if (withAudio)
        {
            auto elapsed = Time::Stopwatch {};
            take.appendAudio(0.0, 0.4);
            check(elapsed.elapsedMilliseconds() < 200.0,
                  "audio does not wait for video");
        }

        Time::sleep(longBusyTime);
        check(take.captureResult(view, 0.3) == Video::CaptureResult::Busy);

        hold.release();
        view.drawsAtOnce = true;
        check(take.captureWaiting(view, 0.3));

        checkClip(take.finishAndDecode(),
                  {{0, 0.0}, {1, 0.1}, {2, 0.2}, {3, 0.3}});
        check(take.encoder->lostFrames() == 0);

        if (withAudio)
        {
            auto demuxer = Video::Mp4Demuxer {};
            check(demuxer.open(take.file.path()));
            check(Maths::nearlyEqual(demuxer.audioTrack().seconds(), 0.4, 0.05));
        }
    }
};

auto tFinishWhileBusy = test("AsyncCapture/finishWaitsForABusyWriter") = []
{
    for (auto withAudio: {false, true})
    {
        auto view = ManualView {};
        auto hold = WriterHold {};
        auto take = Take {hold.patience(), withAudio};

        for (auto index = 0; index < bound; ++index)
            check(take.capture(view, index * 0.1));

        view.completeAll();
        auto finished = take.encoder->finish();
        Threads::runEventLoopFor(longBusyTime);
        check(!finished.isReady());

        hold.release();
        check(take.finishesPromptly());
        checkClip(decodeClip(take.file.path()), {{0, 0.0}, {1, 0.1}, {2, 0.2}});
        check(take.encoder->lostFrames() == 0);
    }
};

auto tFinishWhenStuck = test("AsyncCapture/finishGivesUpOnAStuckWriter") = []
{
    auto view = ManualView {};
    auto hold = WriterHold {};
    auto take = Take {hold.patience(Time::MS {100}), true};

    for (auto index = 0; index < bound; ++index)
        check(take.capture(view, index * 0.1));

    view.completeAll();
    check(take.finishesPromptly());
    check(take.encoder->lostFrames() == bound);
};

auto tDestroyedWhileBusy =
    test("AsyncCapture/theEncoderCanGoWhileTheWriterIsBusy") = []
{
    auto hold = WriterHold {};

    {
        auto view = ManualView {};
        auto take = Take {hold.patience()};

        for (auto index = 0; index < bound; ++index)
            check(take.capture(view, index * 0.1));

        view.completeAll();
        Time::sleep(settleTime);
    }

    check(Time::waitUntil(
        [&] { return hold.movieIsGone(); }, promptly, Time::MS {2}));
};

auto tFailedWriter = test("AsyncCapture/aFailedWriterReportsItsFrames") = []
{
    auto view = ManualView {};
    view.drawsAtOnce = true;
    auto take = Take {{}, true};

    check(take.captureWaiting(view, 0.5));
    check(take.captureWaiting(view, 0.5), "a repeated time fails the writer");

    check(pumpUntil(
        [&]
        {
            return take.captureResult(view, 0.6)
                   == Video::CaptureResult::Unavailable;
        }));

    auto accepted = view.pending.size();
    auto elapsed = Time::Stopwatch {};
    take.appendAudio(0.5, 1.5);
    check(elapsed.elapsedMilliseconds() < (double) promptly.count);

    check(take.finishesPromptly());
    check(take.encoder->lostFrames() == accepted);
};

auto tFirstCaptureBusy =
    test("AsyncCapture/aBusyFirstCaptureIsNotUnavailable") = []
{
    check(Video::makeEncoder()->captureNativeContent(
              *makeOwned<Graphics::View>(), 1.f, 0.0)
          == Video::CaptureResult::Unavailable);

    if (!hasMetal())
        return;

    auto view = ColorView {};
    auto& target = static_cast<Graphics::View&>(view);
    PictureBuffer pictures[GPU::StreamingBuffers::framesInFlight];
    auto take = Take {};
    auto hold = QueueHold {};

    for (auto& picture: pictures)
        target.renderNativeContentToTargetAsync(
            picture.buffer.get(), 1.f, [](bool) {});

    check(take.captureResult(view, 0.0) == Video::CaptureResult::Busy);

    hold.release();
    check(take.captureWaiting(view, 0.0));
    take.encoder->finish().waitFor(threadTestBound);
    check(decodeClip(take.file.path()).frames.size() == 1);
};

// Without the event loop, and faster than real time.
auto tOfflineRender = test("AsyncCapture/anOfflineRenderKeepsEveryFrame") = []
{
    constexpr auto frames = 600;
    constexpr auto fps = 50;

    struct Sound
    {
        bool present = false;
        double start = 0.0;
        double end = 0.0;
    };

    auto seconds = (double) frames / fps;

    for (auto sound: {Sound {},
                      Sound {true, 0.0, seconds},
                      Sound {true, 0.0, 1.0},
                      Sound {true, 8.0, seconds},
                      Sound {true, 0.0, 0.0}})
    {
        auto view = ManualView {};
        view.drawsAtOnce = true;
        auto take = Take {{}, sound.present};
        auto accepted = 0;

        for (auto index = 0; index < frames; ++index)
        {
            auto time = (double) index / fps;
            accepted += take.captureWaiting(view, time) ? 1 : 0;

            if (time >= sound.start && time < sound.end)
                take.appendAudio(time, time + 1.0 / fps);
        }

        check(accepted == frames);
        check(take.finishesPromptly());
        check(take.encoder->lostFrames() == 0);

        auto demuxer = Video::Mp4Demuxer {};
        check(demuxer.open(take.file.path()));
        check(demuxer.samples().size() == frames,
              Strings::format("{} frames in the file with sound from {} to {}",
                              demuxer.samples().size(),
                              sound.start,
                              sound.end));

        if (sound.end > sound.start)
            check(Maths::nearlyEqual(demuxer.audioTrack().seconds(),
                                     sound.end - sound.start,
                                     0.1),
                  Strings::format("{}s of audio", demuxer.audioTrack().seconds()));
    }
};
} // namespace AsyncCaptureTests
