#include "Encoder.h"

#include "Encode/AacEncoder-Linux.h"
#include "Encode/H264Encoder-Linux.h"
#include "Mux/MovieInterleaver.h"

#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Threads/Thread.h>
#include <eacp/Core/Utils/Format.h>
#include <eacp/Core/Utils/Logging.h>
#include <eacp/Graphics/Image/Image.h>

#include <algorithm>
#include <cmath>
#include <deque>
#include <variant>

namespace eacp::Video
{
namespace
{
constexpr auto mostQueuedPictures = 4;
constexpr auto videoTimescale = 90000;

// Closer pictures would share a time in the file.
constexpr auto smallestPictureGap = 2.0 / videoTimescale;

// A block this close to the end of the one before continues it; further away,
// silence fills the gap or the overlap is cut.
constexpr auto audioTimeTolerance = 0.01;

struct Picture
{
    Vector<std::uint8_t> bgra;
    double seconds = 0.0;
};

// Planar, every channel numFrames long.
struct AudioBlock
{
    AudioBlock() = default;

    AudioBlock(int channels, int frames)
        : numChannels(channels)
        , numFrames(frames)
    {
        samples.resize(channels * frames, 0.f);
    }

    Vector<float> samples;
    int numChannels = 0;
    int numFrames = 0;
    double seconds = 0.0;
};

using Job = std::variant<Picture, AudioBlock>;

AudioBlock copyOf(const AudioBuffer& buffer, int numChannels, double seconds)
{
    auto block =
        AudioBlock {std::min(numChannels, buffer.numChannels), buffer.numFrames};
    block.seconds = seconds;

    for (auto channel = 0; channel < block.numChannels; ++channel)
        std::ranges::copy(buffer.channel(channel),
                          block.samples.data() + channel * block.numFrames);

    return block;
}

class LinuxEncoder final : public Encoder
{
public:
    ~LinuxEncoder() override { stopWorker(); }

    bool begin(const FilePath& path, const EncoderSpec& spec) override
    {
        stopWorker();

        if (!openMovie(path, spec))
        {
            closeCodecs();
            return false;
        }

        {
            auto lock = Threads::ScopedLock {mutex};
            state = State::Recording;
            failure.clear();
            pictureWidth = h264->width();
            pictureHeight = h264->height();
            audioSpec = spec.audio;
            numBusyPictures = 0;
        }

        worker.start([this] { run(); });
        return true;
    }

    void appendImage(const Graphics::Image& image, double ptsSeconds) override
    {
        auto picture = Picture {};
        picture.seconds = ptsSeconds;
        auto width = 0;
        auto height = 0;

        {
            auto lock = Threads::ScopedLock {mutex};

            if (!isAccepting() || !std::isfinite(ptsSeconds))
                return;

            if (!hasRoomForPicture())
            {
                ++numBusyPictures;
                return;
            }

            width = pictureWidth;
            height = pictureHeight;

            if (image.width() < width || image.height() < height)
            {
                LOGF("Video: a {}x{} picture does not fill a {}x{} video",
                     image.width(),
                     image.height(),
                     width,
                     height);
                return;
            }

            ++numPicturesBeingCopied;

            if (!spareBuffers.empty())
            {
                picture.bgra = std::move(spareBuffers.back());
                spareBuffers.pop_back();
            }
        }

        picture.bgra.resize(width * height * 4);
        compositeOverBlackBGRA(image, picture.bgra.data(), width, height, width * 4);

        auto lock = Threads::ScopedLock {mutex};
        --numPicturesBeingCopied;

        if (!isAccepting())
            return;

        pictures.push_back(std::move(picture));
        workArrived.notifyOne();
    }

    void appendAudio(const AudioBuffer& buffer, double ptsSeconds) override
    {
        if (!buffer.isValid() || !std::isfinite(ptsSeconds))
            return;

        auto lock = Threads::ScopedLock {mutex};

        if (!isAccepting() || !audioSpec)
            return;

        auto spec = *audioSpec;
        lock.unlock();
        auto block = copyOf(buffer, spec.numChannels, ptsSeconds);
        lock.lock();

        roomMade.wait(lock,
                      [&]
                      {
                          return !isAccepting() || numQueuedAudioFrames == 0
                                 || numQueuedAudioFrames + block.numFrames
                                        <= spec.sampleRate;
                      });

        if (!isAccepting())
            return;

        numQueuedAudioFrames += block.numFrames;
        audioBlocks.push_back(std::move(block));
        workArrived.notifyOne();
    }

    bool acceptsAudio() const override
    {
        auto lock = Threads::ScopedLock {mutex};
        return isAccepting() && audioSpec.has_value();
    }

    void waitUntilReady(Time::MS timeout) override
    {
        auto lock = Threads::ScopedLock {mutex};
        roomMade.waitFor(
            lock, timeout, [&] { return !isAccepting() || hasRoomForPicture(); });
    }

    Threads::Async<void> finish() override
    {
        auto promise = Threads::AsyncPromise<void> {};
        auto result = promise.get();
        auto lock = Threads::ScopedLock {mutex};

        if (state != State::Recording)
        {
            promise.resolve();
            return result;
        }

        completion = promise;
        state = State::Finishing;
        workArrived.notifyOne();
        roomMade.notifyAll();
        return result;
    }

private:
    enum class State
    {
        Idle,
        Recording,
        Finishing,
        Abandoned
    };

    bool isAccepting() const { return state == State::Recording && failure.empty(); }

    bool hasRoomForPicture() const
    {
        return (int) pictures.size() + numPicturesBeingCopied < mostQueuedPictures;
    }

    bool isAbandoned() const
    {
        auto lock = Threads::ScopedLock {mutex};
        return state == State::Abandoned;
    }

    // Lets a recording that is finishing complete its file; abandons any other.
    void stopWorker()
    {
        {
            auto lock = Threads::ScopedLock {mutex};

            if (state == State::Recording)
                state = State::Abandoned;

            workArrived.notifyOne();
            roomMade.notifyAll();
        }

        if (worker.isJoinable())
            worker.join();

        closeCodecs();

        auto lock = Threads::ScopedLock {mutex};
        pictures.clear();
        audioBlocks.clear();
        numQueuedAudioFrames = 0;
        state = State::Idle;
    }

    bool openMovie(const FilePath& path, const EncoderSpec& spec)
    {
        if (spec.video.codec != VideoCodec::H264)
        {
            LOG("Video: this system cannot write HEVC with alpha");
            return false;
        }

        auto fps = spec.video.fps > 0 ? spec.video.fps : 60;
        auto movieSpec = MovieInterleaverSpec {};
        movieSpec.secondsPerPicture = 1.0 / fps;

        if (spec.audio)
        {
            if (!aac.emplace().begin(*spec.audio))
                return false;

            movieSpec.tracks.audio = {.audioSpecificConfig =
                                          aac->audioSpecificConfig(),
                                      .primingFrames = aacPrimingFrames};
            movieSpec.audioSampleRate = spec.audio->sampleRate;
        }

        if (!h264.emplace().begin(spec.video))
            return false;

        movieSpec.tracks.video = {.width = h264->width(),
                                  .height = h264->height(),
                                  .timescale = videoTimescale};

        if (!movie.emplace().open(path, movieSpec))
        {
            LOG("Video: cannot write to ", path.str());
            return false;
        }

        moviePath = path;
        audioStart.reset();
        numEncodedAudioFrames = 0;
        numCutAudioFrames = 0;
        lastPictureSeconds.reset();
        numLatePictures = 0;
        return true;
    }

    void closeCodecs()
    {
        h264.reset();
        aac.reset();
        movie.reset();
    }

    void run()
    {
        while (auto job = nextJob())
        {
            auto problem =
                std::visit([this](auto& work) { return encode(work); }, *job);
            recycle(*job);

            if (!problem.empty())
                fail(problem);
        }

        if (!isAbandoned())
            complete();
    }

    // Blocks for the earliest thing queued; nothing once the recording is over.
    std::optional<Job> nextJob()
    {
        auto lock = Threads::ScopedLock {mutex};

        workArrived.wait(lock,
                         [this]
                         {
                             return state != State::Recording || !pictures.empty()
                                    || !audioBlocks.empty();
                         });

        if (state == State::Abandoned || (pictures.empty() && audioBlocks.empty()))
            return {};

        auto audioIsNext =
            pictures.empty()
            || (!audioBlocks.empty()
                && audioBlocks.front().seconds <= pictures.front().seconds);

        auto job = audioIsNext ? takeAudio() : takePicture();
        roomMade.notifyAll();
        return job;
    }

    Job takeAudio()
    {
        auto block = std::move(audioBlocks.front());
        audioBlocks.pop_front();
        numQueuedAudioFrames -= block.numFrames;
        return block;
    }

    Job takePicture()
    {
        auto picture = std::move(pictures.front());
        pictures.pop_front();
        return picture;
    }

    void recycle(Job& job)
    {
        if (auto* picture = std::get_if<Picture>(&job))
        {
            auto lock = Threads::ScopedLock {mutex};
            spareBuffers.push_back(std::move(picture->bgra));
        }
    }

    // Returns what went wrong, if anything.
    std::string encode(const Picture& picture)
    {
        auto seconds = notBeforeStart(picture.seconds);

        if (lastPictureSeconds && seconds - *lastPictureSeconds < smallestPictureGap)
        {
            ++numLatePictures;
            return {};
        }

        auto encoded = h264->encode(picture.bgra.data(), h264->width() * 4, seconds);

        if (!encoded)
            return "the H.264 encoder failed";

        lastPictureSeconds = seconds;
        return movie->addVideo(encoded->accessUnit, seconds) ? "" : writeProblem();
    }

    std::string encode(const AudioBlock& block)
    {
        if (!audioStart)
            audioStart = notBeforeStart(block.seconds);

        auto sampleRate = static_cast<double>(audioSampleRate());
        auto position = std::llround((block.seconds - *audioStart) * sampleRate);
        auto gap = position - numEncodedAudioFrames;

        if (std::abs((double) gap) <= audioTimeTolerance * sampleRate)
            return encodeFrom(block, 0);

        if (gap < 0)
        {
            auto numCut = (int) std::min(-gap, (long long) block.numFrames);
            numCutAudioFrames += numCut;
            return encodeFrom(block, numCut);
        }

        auto problem = encodeSilence(gap);
        return problem.empty() ? encodeFrom(block, 0) : problem;
    }

    std::string encodeSilence(std::int64_t numFrames)
    {
        while (numFrames > 0 && !isAbandoned())
        {
            auto count = std::min(numFrames, std::int64_t {aacFrameLength});
            auto problem = encodeFrom(AudioBlock {1, (int) count}, 0);

            if (!problem.empty())
                return problem;

            numFrames -= count;
        }

        return {};
    }

    std::string encodeFrom(const AudioBlock& block, int firstFrame)
    {
        auto channels = Vector<const float*> {};

        for (auto channel = 0; channel < block.numChannels; ++channel)
            channels.push_back(block.samples.data() + channel * block.numFrames
                               + firstFrame);

        auto buffer = AudioBuffer {.channels = channels.data(),
                                   .numChannels = block.numChannels,
                                   .numFrames = block.numFrames - firstFrame};
        auto written = true;
        auto encoded = aac->encode(buffer, audioWriter(written));
        numEncodedAudioFrames += buffer.numFrames;

        if (!encoded)
            return "the AAC encoder failed";

        return written ? "" : writeProblem();
    }

    AacFrameCallback audioWriter(bool& written)
    {
        return [this, &written](const EncodedAacFrame& frame)
        {
            auto seconds =
                *audioStart + (double) frame.presentationTime / audioSampleRate();
            written =
                written && movie->addAudio(frame.bytes, seconds, frame.duration);
        };
    }

    double notBeforeStart(double seconds) const
    {
        return std::max(seconds, movie->startSeconds().value_or(seconds));
    }

    // Set before the worker starts, and left alone while it runs.
    int audioSampleRate() const { return audioSpec->sampleRate; }

    std::string writeProblem() const { return "cannot write " + moviePath.str(); }

    void fail(const std::string& problem)
    {
        LOG("Video: the recording failed: ", problem);

        auto lock = Threads::ScopedLock {mutex};
        failure = problem;
        pictures.clear();
        audioBlocks.clear();
        numQueuedAudioFrames = 0;
        roomMade.notifyAll();
    }

    std::string finishMovie()
    {
        auto written = true;

        if (aac && !aac->finish(audioWriter(written)))
            return "the AAC encoder failed";

        if (!lastPictureSeconds)
            return "it has no picture";

        return movie->finish() && written ? "" : writeProblem();
    }

    void complete()
    {
        if (!hasFailed())
        {
            auto problem = finishMovie();

            if (!problem.empty())
                fail(problem);
        }

        logDrops();
        closeCodecs();

        auto lock = Threads::ScopedLock {mutex};
        spareBuffers.clear();
        state = State::Idle;

        Threads::callAsync(
            [promise = completion, problem = failure]
            {
                if (problem.empty())
                    promise.resolve();
                else
                    promise.reject("Video: the recording failed: " + problem);
            });
    }

    bool hasFailed() const
    {
        auto lock = Threads::ScopedLock {mutex};
        return !failure.empty();
    }

    void logDrops() const
    {
        auto lock = Threads::ScopedLock {mutex};

        if (numBusyPictures > 0)
            LOGF("Video: {} pictures dropped, the encoder was busy",
                 numBusyPictures);

        if (numLatePictures > 0)
            LOGF("Video: {} pictures dropped, no later than the one before",
                 numLatePictures);

        if (numCutAudioFrames > 0)
            LOGF("Video: {} audio frames dropped, the time was already recorded",
                 numCutAudioFrames);
    }

    mutable Threads::Mutex mutex;
    Threads::ConditionVariable workArrived;
    Threads::ConditionVariable roomMade;

    State state = State::Idle;
    std::string failure;
    int pictureWidth = 0;
    int pictureHeight = 0;
    std::optional<AudioSpec> audioSpec;
    std::deque<Picture> pictures;
    std::deque<AudioBlock> audioBlocks;
    Vector<Vector<std::uint8_t>> spareBuffers;
    int numPicturesBeingCopied = 0;
    int numQueuedAudioFrames = 0;
    int numBusyPictures = 0;
    Threads::AsyncPromise<void> completion;

    // The worker's own while it runs.
    std::optional<H264Encoder> h264;
    std::optional<AacEncoder> aac;
    std::optional<MovieInterleaver> movie;
    FilePath moviePath;
    std::optional<double> audioStart;
    std::int64_t numEncodedAudioFrames = 0;
    std::int64_t numCutAudioFrames = 0;
    std::optional<double> lastPictureSeconds;
    int numLatePictures = 0;

    Threads::Thread worker {{.name = "Video Encoder"}};
};
} // namespace

bool canEncode(VideoCodec codec)
{
    return codec == VideoCodec::H264 && H264Encoder::isAvailable();
}

OwningPointer<Encoder> makeEncoder()
{
    return makeOwned<LinuxEncoder>();
}
} // namespace eacp::Video
