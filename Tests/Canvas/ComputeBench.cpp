// CanvasComputeBench executor|device repeats scenes.txt records.bin [more pairs]
//
// Times every scene on eacp-canvas and on ComputeCanvas (alpha scenes) or
// ComputeColorCanvas (rgba and opaque), `repeats` times each, and prints per
// scene the median of each, whether the bytes are identical, and where the
// compute canvas's median run spent its time (milliseconds). An error, or a
// device that is no longer valid, ends the run at once with exit code 3.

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
    Vector<std::uint8_t> bytes;
};

Mask pixelsOf(CanvasGPU::ComputeCanvas& canvas)
{
    return canvas.getMask();
}

ColorBitmap pixelsOf(CanvasGPU::ComputeColorCanvas& canvas)
{
    return canvas.getBitmap();
}

// False when the canvas refuses the scene.
template <typename CanvasType>
bool drawOnce(Run& run,
              const Scene& scene,
              const Records& records,
              CanvasGPU::Backend backend)
{
    auto pixels = std::optional<decltype(pixelsOf(std::declval<CanvasType&>()))> {};
    auto isDrawn = false;
    run.seconds = secondsOf(
        [&]
        {
            auto canvas = CanvasType {scene.width, scene.height, backend};
            isDrawn = replayOn(canvas, scene, records);
            run.targetSeconds = secondsOf([&] { pixels = pixelsOf(canvas); });
            run.stats = canvas.statistics();
        });
    run.bytes = bytesOf(*pixels);
    return isDrawn;
}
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

    CanvasComputeCommon::requireWarpForBasicRenderDriver();

    if (useDevice)
    {
        if (!CanvasGPU::ComputeCanvas::hasDevice())
        {
            std::fprintf(stderr, "no GPU device\n");
            return 1;
        }

        CanvasComputeCommon::requireAdapter();
        CanvasComputeCommon::requireSameDevice("start");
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
            auto replayed = std::optional<std::pair<Vector<std::uint8_t>, int>> {};
            auto cpuTimes = Vector<double> {};

            for (auto r = 0; r < repeats; ++r)
                cpuTimes.add(
                    secondsOf([&] { replayed = replayBytes(scene, records); }));

            if (!replayed)
            {
                std::printf("%s unsupported\n", scene.name.c_str());
                continue;
            }

            const auto* expected = &replayed->first;
            std::sort(cpuTimes.begin(), cpuTimes.end());

            auto runs = Vector<Run> {};
            auto isRefused = false;

            try
            {
                for (auto r = 0; r < repeats && !isRefused; ++r)
                    if (isColorFormat(scene.format))
                        isRefused = !drawOnce<CanvasGPU::ComputeColorCanvas>(
                            runs.create(), scene, records, backend);
                    else
                        isRefused = !drawOnce<CanvasGPU::ComputeCanvas>(
                            runs.create(), scene, records, backend);
            }
            catch (const std::exception& error)
            {
                std::printf("%s error %s\n", scene.name.c_str(), error.what());
                CanvasComputeCommon::stopOnDeviceFailure(scene.name, error.what());
            }

            if (useDevice)
                CanvasComputeCommon::requireSameDevice(scene.name);

            if (isRefused)
            {
                std::printf("%s %d %d %.2f unsupportedOnCompute\n",
                            scene.name.c_str(),
                            scene.width,
                            scene.height,
                            1000 * cpuTimes[repeats / 2]);
                continue;
            }

            std::sort(runs.begin(),
                      runs.end(),
                      [](const Run& a, const Run& b)
                      { return a.seconds < b.seconds; });

            const auto& median = runs[runs.size() / 2];
            const auto& s = median.stats;
            auto differing = 0;
            auto channels = isColorFormat(scene.format) ? 4 : 1;

            for (auto i = 0; i < median.bytes.size(); ++i)
                if (median.bytes[i] != (*expected)[i] && differing++ < 4)
                    std::fprintf(stderr,
                                 "%s differs at %d %d channel %d: %d, not %d\n",
                                 scene.name.c_str(),
                                 i / channels % scene.width,
                                 i / channels / scene.width,
                                 i % channels,
                                 median.bytes[i],
                                 (*expected)[i]);
            auto ms = [](double seconds) { return 1000 * seconds; };

            std::printf(
                "%s %d %d %.2f %.2f %s | %d %d %d | %.2f %.2f %.2f %.2f %.2f "
                "%.2f %.2f | %lld %lld %lld %lld %.2f %lld\n",
                scene.name.c_str(),
                scene.width,
                scene.height,
                ms(cpuTimes[cpuTimes.size() / 2]),
                ms(median.seconds),
                median.bytes == *expected ? "yes" : "NO",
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
