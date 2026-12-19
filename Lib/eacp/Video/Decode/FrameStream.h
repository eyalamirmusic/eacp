#pragma once

#include "Decoder.h"

#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Threads/Thread.h>

#include <deque>

namespace eacp::Video
{
struct StreamOptions
{
    // Frames decoded ahead of the playhead.
    int queueDepth = 4;

    // open() lowers queueDepth until the queue fits, to a floor of one frame.
    int maxQueueBytes = 512 * 1024 * 1024;
};

// Decodes ahead on its own thread. frameAt() only moves forwards: seek() before
// a backwards jump.
class FrameStream
{
public:
    FrameStream();
    ~FrameStream();

    FrameStream(const FrameStream&) = delete;
    FrameStream& operator=(const FrameStream&) = delete;

    bool open(const FilePath& path, const StreamOptions& options = {});

    // `decoderToUse` must already be open.
    bool open(OwningPointer<Decoder> decoderToUse,
              const StreamOptions& options = {});

    void close();
    bool isOpen() const;

    constexpr const VideoInfo& info() const { return videoInfo; }

    // Never blocks: returns the previous frame while nothing newer is ready.
    VideoFrame frameAt(double seconds);

    // Returns the best frame available if the timeout expires.
    VideoFrame waitForFrameAt(double seconds, Time::MS timeout);

    // Returns at once; frameAt() keeps returning the previous frame until the
    // decode thread has sought.
    void seek(double seconds, SeekMode mode = SeekMode::Accurate);

    bool hasReachedEnd() const;

    struct Stats
    {
        // Not reset by seek().
        std::uint64_t decoded = 0;

        // Passed by the playhead without being drawn; excludes frames dropped
        // by a seek.
        std::uint64_t skipped = 0;

        // frameAt() calls that returned the previous frame again.
        std::uint64_t starved = 0;

        int queued = 0;
        int depth = 0;
    };

    Stats stats() const;

    static int depthWithinBudget(const VideoInfo& info,
                                 const StreamOptions& options);

    // Runs on the decode thread; keep it short. Passing {} clears it.
    void setFrameReadyCallback(Callback callback);

private:
    void startDecodeThread();
    void stopDecodeThread();
    void decodeLoop();

    void advanceTo(double seconds);

    bool atEnd() const;

    OwningPointer<Decoder> decoder;
    VideoInfo videoInfo;
    int queueDepth = 4;

    VideoFrame current;

    std::deque<VideoFrame> queue;
    mutable Threads::Mutex mutex;
    Threads::ConditionVariable spaceAvailable;
    Threads::ConditionVariable frameAvailable;

    std::uint64_t framesDecoded = 0;
    std::uint64_t framesSkipped = 0;
    std::uint64_t framesStarved = 0;

    bool stopping = false;
    bool endOfStream = false;
    std::optional<double> pendingSeek;
    SeekMode pendingSeekMode = SeekMode::Accurate;

    Threads::Mutex callbackMutex;
    Callback frameReady = [] {};

    Threads::Thread decodeThread;
};
} // namespace eacp::Video
