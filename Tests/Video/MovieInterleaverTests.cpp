#include "MovieLayout.h"

#include <eacp/Video/Mux/MovieInterleaver.h>

namespace MovieInterleaverTests
{
using namespace nano;
using namespace Mp4MuxerTests;

constexpr auto pictureSeconds = 0.05;
constexpr auto audioFrameSeconds = 1024.0 / 48000.0;

struct InterleavedMovie : MuxedFile
{
    explicit InterleavedMovie(const Video::Mp4MuxerSpec& tracks)
    {
        check(interleaver.open(file.path(),
                               {.tracks = tracks,
                                .secondsPerPicture = pictureSeconds,
                                .audioSampleRate = 48000}));
    }

    void addPicture(double seconds)
    {
        auto fill = static_cast<std::uint8_t>(numPictures + 1);
        auto unit = numPictures == 0 ? keyframeUnit(idrNal(fill))
                                     : deltaUnit(deltaNal(fill));
        check(interleaver.addVideo(unit, seconds));
        ++numPictures;
    }

    void addAudioFrame(double seconds)
    {
        auto frame = Bytes {1, 2, 3, 4};
        check(interleaver.addAudio(frame, seconds, 1024));
    }

    void addPictures(double from, double to)
    {
        for (auto time = from; time < to - 1e-6; time += pictureSeconds)
            addPicture(time);
    }

    void addAudio(double from, double to)
    {
        for (auto time = from; time < to - 1e-6; time += audioFrameSeconds)
            addAudioFrame(time);
    }

    void finish()
    {
        check(interleaver.finish());
        check(load());
    }

    Video::MovieInterleaver interleaver;
    int numPictures = 0;
};

auto tOneTrackIsNotHeld = test("MovieInterleaver/videoAloneIsWrittenAtOnce") = []
{
    auto movie = InterleavedMovie {videoSpec()};
    check(!movie.interleaver.startSeconds());

    movie.addPicture(7.5);
    check(movie.interleaver.startSeconds() == 7.5);

    movie.addPicture(7.7);
    movie.finish();

    auto times = sampleTimesOf(movie, 0);
    check(times.size() == 2);
    check(times[0] == 0.0);
    check(Maths::nearlyEqual(times[1], 0.2, 1e-6));
};

auto tUnevenArrival = test("MovieInterleaver/tracksArrivingUnevenlyAreMerged") = []
{
    auto movie = InterleavedMovie {videoAndAudioSpec()};

    for (auto second = 0; second < 4; ++second)
    {
        movie.addAudio(second, second + 0.9);
        movie.addPictures(second, second + 0.9);
    }

    movie.finish();
    check(samplesOf(movie, 0).size() == movie.numPictures);
    check(worstInterleaving(movie) < 1e-3);
};

auto tEarliestSampleStarts =
    test("MovieInterleaver/movieStartsAtTheEarliestSample") = []
{
    auto movie = InterleavedMovie {videoAndAudioSpec()};

    movie.addPictures(10.3, 11.0);
    check(!movie.interleaver.startSeconds());

    movie.addAudio(10.0, 11.0);
    check(movie.interleaver.startSeconds() == 10.0);
    movie.finish();

    check(Maths::nearlyEqual(sampleTimesOf(movie, 0)[0], 0.3, 0.002));
    check(Maths::nearlyEqual(sampleTimesOf(movie, 1)[0], 0.0, 0.002));
};

auto tMissingTrack = test("MovieInterleaver/aTrackWithoutSamplesIsNotAwaited") = []
{
    auto movie = InterleavedMovie {videoAndAudioSpec()};

    movie.addPictures(0.0, 1.0);
    check(!movie.interleaver.startSeconds());

    movie.addPictures(1.0, 3.0);
    check(movie.interleaver.startSeconds() == 0.0);
    movie.finish();

    check(movie.demuxer.samples().size() == movie.numPictures);
    check(!movie.demuxer.audioTrack().present);
};

auto tTrackEndsEarly = test("MovieInterleaver/aTrackMayEndEarly") = []
{
    auto movie = InterleavedMovie {videoAndAudioSpec()};

    movie.addPictures(0.0, 0.5);
    movie.addAudio(0.0, 4.0);
    movie.finish();

    check(movie.demuxer.samples().size() == movie.numPictures);
    check(Maths::nearlyEqual(movie.demuxer.audioTrack().seconds(), 4.0, 0.03));
    check(worstInterleaving(movie) < 1e-3);
};

auto tAudioUnits = test("MovieInterleaver/audioSamplesLastExactlyOneFrame") = []
{
    auto movie = InterleavedMovie {videoAndAudioSpec()};

    movie.addPicture(1000.0 / 3.0);
    movie.addAudio(1000.0 / 3.0 + 0.01, 1000.0 / 3.0 + 5.0);
    movie.finish();

    auto runs = movie.sampleTable(1, "stts");
    check(readBE(runs, 4, 4) == 1);
    check(readBE(runs, 12, 4) == 1024);
};
} // namespace MovieInterleaverTests
