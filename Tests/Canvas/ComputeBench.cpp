// CanvasComputeBench executor|device repeats scenes.txt records.bin [more pairs]
//
// Times every scene on eacp-canvas and on ComputeCanvas, `repeats` times each,
// and prints per scene the median of each, whether the pixels are identical,
// and where the compute canvas's median run spent its time (milliseconds).

#include "Common.h"
#include "ComputeCommon.h"

#include <eacp/CanvasGPU/ComputeCanvas.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>

using namespace CanvasTesting;

namespace
{
double secondsOf(auto&& body)
{
    auto started = std::chrono::steady_clock::now();
    body();
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - started)
        .count();
}

struct Run
{
    double seconds = 0;
    double targetSeconds = 0;
    CanvasGPU::CoverageStatistics stats;
    Mask mask;
};
} // namespace

int main(int argc, char* argv[])
{
    if (argc < 5 || argc % 2 != 1)
    {
        std::fprintf(stderr,
                     "usage: CanvasComputeBench executor|device repeats scenes.txt "
                     "records.bin ...\n");
        return 2;
    }

    auto useDevice = std::string_view {argv[1]} == "device";
    auto backend =
        useDevice ? CanvasGPU::Backend::device : CanvasGPU::Backend::executor;
    auto repeats = std::max(1, std::atoi(argv[2]));

    if (useDevice)
    {
        if (!CanvasGPU::ComputeCanvas::hasDevice())
        {
            std::fprintf(stderr, "no GPU device\n");
            return 1;
        }

        CanvasComputeCommon::requireAdapter();
    }

    std::printf("# backend %s adapter %s, median of %d\n",
                argv[1],
                useDevice ? CanvasGPU::ComputeCanvas::deviceName().c_str() : "-",
                repeats);
    std::printf("# scene width height cpu compute identical | fills submissions "
                "paints | edges plan upload submit gpu readback target | "
                "largest grant, thread used, submission bound, submission "
                "used; longest submission, its use\n");

    for (auto arg = 3; arg + 1 < argc; arg += 2)
    {
        auto scenes = readScenes(FilePath {argv[arg]});
        auto records = readRecords(FilePath {argv[arg + 1]});

        for (const auto& scene: scenes)
        {
            auto expected = std::optional<Mask> {};
            auto cpuTimes = Vector<double> {};

            for (auto r = 0; r < repeats; ++r)
                cpuTimes.add(secondsOf([&] { expected = replay(scene, records); }));

            if (!expected)
            {
                std::printf("%s unsupported\n", scene.name.c_str());
                continue;
            }

            auto runs = Vector<Run> {};

            for (auto r = 0; r < repeats; ++r)
            {
                auto& run = runs.create();
                run.seconds = secondsOf(
                    [&]
                    {
                        auto canvas = CanvasGPU::ComputeCanvas {
                            scene.width, scene.height, backend};
                        replayOn(canvas, scene, records);
                        run.targetSeconds =
                            secondsOf([&] { run.mask = canvas.getMask(); });
                        run.stats = canvas.statistics();
                    });
            }

            std::sort(cpuTimes.begin(), cpuTimes.end());
            std::sort(runs.begin(),
                      runs.end(),
                      [](const Run& a, const Run& b)
                      { return a.seconds < b.seconds; });

            const auto& median = runs[runs.size() / 2];
            const auto& s = median.stats;
            auto differing = 0;

            for (auto i = 0; i < median.mask.pixels.size(); ++i)
                if (median.mask.pixels[i] != expected->pixels[i] && differing++ < 4)
                    std::fprintf(stderr,
                                 "%s differs at %d %d: %d, not %d\n",
                                 scene.name.c_str(),
                                 i % scene.width,
                                 i / scene.width,
                                 median.mask.pixels[i],
                                 expected->pixels[i]);
            auto ms = [](double seconds) { return 1000 * seconds; };

            std::printf(
                "%s %d %d %.2f %.2f %s | %d %d %d | %.2f %.2f %.2f %.2f %.2f "
                "%.2f %.2f | %lld %lld %lld %lld %.2f %lld\n",
                scene.name.c_str(),
                scene.width,
                scene.height,
                ms(cpuTimes[cpuTimes.size() / 2]),
                ms(median.seconds),
                median.mask.pixels == expected->pixels ? "yes" : "NO",
                s.fills,
                s.submissions,
                s.paints,
                ms(s.edgeSeconds),
                ms(s.planSeconds),
                ms(s.uploadSeconds),
                ms(s.coverageSeconds),
                ms(s.gpuSeconds),
                ms(s.readbackSeconds),
                ms(median.targetSeconds),
                (long long) s.largestGrant,
                (long long) s.largestThreadUsed,
                (long long) s.largestSubmissionBound,
                (long long) s.largestSubmissionUsed,
                ms(s.longestSubmission),
                (long long) s.longestSubmissionUsed);
            std::fflush(stdout);
        }
    }

    return 0;
}
