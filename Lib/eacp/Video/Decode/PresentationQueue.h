#pragma once

#include "VideoFrame.h"

#include "../Demux/Mp4Demuxer.h"

#include <optional>

namespace eacp::Video
{
// Puts pictures decoded in sample order back in the order they are shown.
class PresentationQueue
{
public:
    PresentationQueue() = default;
    explicit PresentationQueue(const Vector<Mp4Sample>& samples);

    // Whether any sample is shown out of decode order, as B-frames are.
    bool reorders() const;

    // The last sample that starts by `time`, or the first of the movie.
    int sampleAt(std::int64_t time) const;

    // Until the next sample is shown, in the track's timescale.
    std::int64_t durationOf(int sample) const;

    // Drops what is held and awaits the pictures of `firstSample` and of the
    // samples after it.
    void restart(int firstSample);

    // An invalid frame stands for a picture that is not shown. False for a sample
    // that is not awaited.
    bool add(int sample, VideoFrame frame);

    // The next picture in presentation order, once it has been added.
    std::optional<VideoFrame> takeNext();

    int heldFrames() const { return held.size(); }
    bool hasTakenAll() const { return next == order.size(); }

private:
    struct HeldFrame
    {
        int position = 0;
        VideoFrame frame;
    };

    void skipEarlierSamples();

    // Samples by position in the presentation, and the other way round.
    Vector<int> order;
    Vector<int> positions;

    // By position.
    Vector<std::int64_t> times;
    Vector<std::uint32_t> sampleDurations;

    Vector<HeldFrame> held;
    int next = 0;
    int first = 0;
};
} // namespace eacp::Video
