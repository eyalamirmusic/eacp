#include "Common.h"

#include <eacp/Video/Decode/PresentationQueue.h>

using namespace nano;

namespace PresentationQueueTests
{
using namespace eacp;

Vector<Video::Mp4Sample>
    samplesShownAt(std::initializer_list<std::int64_t> presentationTimes)
{
    auto samples = Vector<Video::Mp4Sample> {};

    for (auto time: presentationTimes)
        samples.push_back({.presentationTime = time, .duration = 10});

    return samples;
}

Video::VideoFrame frameOf(int sample)
{
    return Video::VideoFrame::fromPixels({}, {.seconds = (double) sample});
}

// The sample a frame was made for, or -1 when none is due.
int takeSample(Video::PresentationQueue& queue)
{
    auto frame = queue.takeNext();
    return frame ? (int) frame->seconds() : -1;
}

auto tReorders = test("PresentationQueue/handsOutPicturesInPresentationOrder") = []
{
    auto queue = Video::PresentationQueue {samplesShownAt({0, 40, 20, 10, 30})};
    queue.restart(0);

    auto taken = Vector<int> {};

    for (auto sample: {0, 1, 2, 3, 4})
    {
        check(queue.add(sample, frameOf(sample)));

        for (auto due = takeSample(queue); due >= 0; due = takeSample(queue))
            taken.push_back(due);
    }

    check(taken == Vector<int> {0, 3, 2, 4, 1});
    check(queue.hasTakenAll());
    check(queue.heldFrames() == 0);
};

auto tMissing = test("PresentationQueue/waitsForAMissingPicture") = []
{
    auto queue = Video::PresentationQueue {samplesShownAt({0, 10, 20})};
    queue.restart(0);

    check(queue.add(1, frameOf(1)));
    check(queue.add(2, frameOf(2)));
    check(takeSample(queue) == -1);
    check(queue.heldFrames() == 2);
    check(!queue.hasTakenAll());
};

auto tUnexpected = test("PresentationQueue/refusesPicturesItDoesNotAwait") = []
{
    auto queue = Video::PresentationQueue {samplesShownAt({0, 10, 20})};
    queue.restart(1);

    check(!queue.add(0, frameOf(0)));
    check(!queue.add(3, frameOf(3)));
    check(queue.add(2, frameOf(2)));
    check(!queue.add(2, frameOf(2)));
    check(queue.add(1, frameOf(1)));
    check(takeSample(queue) == 1);
    check(!queue.add(1, frameOf(1)));
};

auto tRestarts = test("PresentationQueue/restartSkipsEarlierSamples") = []
{
    auto queue = Video::PresentationQueue {samplesShownAt({0, 20, 10, 30, 50, 40})};
    queue.restart(0);
    check(queue.add(0, frameOf(0)));

    queue.restart(3);
    check(queue.heldFrames() == 0);

    for (auto sample: {3, 4, 5})
        check(queue.add(sample, frameOf(sample)));

    check(takeSample(queue) == 3);
    check(takeSample(queue) == 5);
    check(takeSample(queue) == 4);
    check(queue.hasTakenAll());
};

auto tFindsSamples = test("PresentationQueue/findsTheSampleShownAtATime") = []
{
    auto queue = Video::PresentationQueue {samplesShownAt({5, 40, 20})};
    check(queue.reorders());
    check(!Video::PresentationQueue {samplesShownAt({5, 5, 20})}.reorders());

    check(queue.sampleAt(0) == 0);
    check(queue.sampleAt(5) == 0);
    check(queue.sampleAt(39) == 2);
    check(queue.sampleAt(40) == 1);
    check(queue.sampleAt(1000) == 1);

    check(queue.durationOf(0) == 15);
    check(queue.durationOf(2) == 20);
    check(queue.durationOf(1) == 10);
};
} // namespace PresentationQueueTests
