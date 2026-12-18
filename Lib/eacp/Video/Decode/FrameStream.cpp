#include "FrameStream.h"

#include <algorithm>

namespace eacp::Video
{
FrameStream::FrameStream() = default;

FrameStream::~FrameStream()
{
    close();
}

bool FrameStream::open(const FilePath& path, const StreamOptions& options)
{
    auto platformDecoder = makeDecoder();

    if (!platformDecoder->open(path))
        return false;

    return open(std::move(platformDecoder), options);
}

bool FrameStream::open(OwningPointer<Decoder> decoderToUse,
                       const StreamOptions& options)
{
    close();

    if (decoderToUse == nullptr)
        return false;

    decoder = std::move(decoderToUse);
    videoInfo = decoder->info();
    queueDepth = depthWithinBudget(videoInfo, options);

    startDecodeThread();
    return true;
}

int FrameStream::depthWithinBudget(const VideoInfo& info,
                                   const StreamOptions& options)
{
    auto requested = std::max(1, options.queueDepth);
    auto frameBytes =
        (std::int64_t) std::max(0, info.width) * std::max(0, info.height) * 4;

    if (frameBytes == 0 || options.maxQueueBytes == 0)
        return requested;

    auto affordable = (int) (options.maxQueueBytes / frameBytes);
    return std::clamp(affordable, 1, requested);
}

void FrameStream::close()
{
    stopDecodeThread();

    decoder = nullptr;
    videoInfo = {};
    current = {};
    queue.clear();
    endOfStream = false;
    pendingSeek.reset();
    framesDecoded = 0;
    framesSkipped = 0;
    framesStarved = 0;
}

bool FrameStream::isOpen() const
{
    return decoder != nullptr;
}

void FrameStream::setFrameReadyCallback(Callback callback)
{
    auto lock = Threads::ScopedLock {callbackMutex};
    frameReady = callback ? std::move(callback) : Callback {[] {}};
}

void FrameStream::startDecodeThread()
{
    stopping = false;
    auto loop = [this] { decodeLoop(); };
    decodeThread.start(loop);
}

void FrameStream::stopDecodeThread()
{
    if (!decodeThread.isJoinable())
        return;

    {
        auto lock = Threads::ScopedLock {mutex};
        stopping = true;
    }

    spaceAvailable.notifyAll();
    decodeThread.join();
}

void FrameStream::decodeLoop()
{
    while (true)
    {
        auto seekTo = std::optional<double> {};
        auto seekMode = SeekMode::Accurate;

        {
            auto lock = Threads::ScopedLock {mutex};

            spaceAvailable.wait(lock,
                                [this]
                                {
                                    return stopping || pendingSeek.has_value()
                                           || (!endOfStream
                                               && (int) queue.size() < queueDepth);
                                });

            if (stopping)
                return;

            if (pendingSeek.has_value())
            {
                seekTo = pendingSeek;
                seekMode = pendingSeekMode;
                pendingSeek.reset();

                queue.clear();
                endOfStream = false;
            }
        }

        if (seekTo.has_value())
        {
            decoder->seek(*seekTo, seekMode);
            continue;
        }

        auto frame = VideoFrame {};
        auto decoded = decoder->nextFrame(frame);

        {
            auto lock = Threads::ScopedLock {mutex};

            if (pendingSeek.has_value())
                continue;

            if (decoded)
            {
                queue.push_back(std::move(frame));
                ++framesDecoded;
            }
            else
            {
                endOfStream = true;
            }
        }

        frameAvailable.notifyAll();

        if (decoded)
        {
            auto callback = Callback {};

            {
                auto lock = Threads::ScopedLock {callbackMutex};
                callback = frameReady;
            }

            callback();
        }
    }
}

void FrameStream::advanceTo(double seconds)
{
    auto dropped = false;

    while (!queue.empty() && queue.front().seconds() <= seconds)
    {
        if (dropped)
            ++framesSkipped;

        current = std::move(queue.front());
        queue.pop_front();
        dropped = true;
    }

    if (dropped)
        spaceAvailable.notifyAll();
}

VideoFrame FrameStream::frameAt(double seconds)
{
    auto lock = Threads::ScopedLock {mutex};
    advanceTo(seconds);

    if (!atEnd() && !current.covers(seconds))
        ++framesStarved;

    return current;
}

VideoFrame FrameStream::waitForFrameAt(double seconds, Time::MS timeout)
{
    auto lock = Threads::ScopedLock {mutex};

    frameAvailable.waitFor(lock,
                           timeout,
                           [this, seconds]
                           {
                               advanceTo(seconds);
                               return current.covers(seconds) || atEnd();
                           });

    return current;
}

void FrameStream::seek(double seconds, SeekMode mode)
{
    {
        auto lock = Threads::ScopedLock {mutex};
        pendingSeek = std::max(0.0, seconds);
        pendingSeekMode = mode;

        endOfStream = false;
    }

    spaceAvailable.notifyAll();
}

bool FrameStream::atEnd() const
{
    return endOfStream && !pendingSeek.has_value() && queue.empty();
}

bool FrameStream::hasReachedEnd() const
{
    auto lock = Threads::ScopedLock {mutex};
    return atEnd();
}

FrameStream::Stats FrameStream::stats() const
{
    auto lock = Threads::ScopedLock {mutex};

    return {
        framesDecoded, framesSkipped, framesStarved, (int) queue.size(), queueDepth};
}
} // namespace eacp::Video
