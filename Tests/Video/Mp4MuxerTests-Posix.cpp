#include "FileSizeLimit-Posix.h"
#include "Mp4MuxerCommon.h"

namespace Mp4MuxerPosixTests
{
using namespace nano;
using namespace Mp4MuxerTests;
using VideoTests::ScopedFileSizeLimit;

auto tReportsFailedSampleWrite = test("Mp4Muxer/reportsFailedSampleWrite") = []
{
    auto file = TemporaryFile {".mp4"};
    auto muxer = Video::Mp4Muxer {};
    auto accepted = 0;
    auto appendedAfterFailure = true;
    auto finished = true;

    {
        auto limit = ScopedFileSizeLimit {256 * 1024};
        muxer.open(file.path(), videoSpec());

        while (accepted < 100
               && appendVideo(
                   muxer, keyframeUnit(idrNal(7, 32 * 1024)), accepted * 10, 10))
            ++accepted;

        appendedAfterFailure = appendVideo(muxer, deltaUnit(deltaNal(8)), 5000, 10);
        finished = muxer.finish();
    }

    check(accepted > 0);
    check(accepted < 100);
    check(!appendedAfterFailure);
    check(!finished);
};

auto tReportsFailedMovieWrite = test("Mp4Muxer/reportsFailedMovieWrite") = []
{
    auto file = TemporaryFile {".mp4"};
    auto muxer = Video::Mp4Muxer {};
    auto appended = false;
    auto finished = true;

    {
        auto limit = ScopedFileSizeLimit {200};
        muxer.open(file.path(), videoSpec());
        appended = appendVideo(muxer, keyframeUnit(idrNal(7)), 0, 10);
        finished = muxer.finish();
    }

    check(appended);
    check(!finished);
};
} // namespace Mp4MuxerPosixTests
