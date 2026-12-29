// CanvasComputeReplay executor|device scenes.txt records.bin [more pairs...]
//
// Replays every scene with eacp-canvas and with ComputeCanvas (alpha scenes) or
// ComputeColorCanvas (rgba and opaque) on the chosen backend, and prints one
// line per scene: its name, size, an FNV-1a hash of the compute canvas's
// bytes, how many pixels differ from eacp-canvas's and the first that does (x
// and row from the bottom), or "unsupported" / "tooWide", or
// "unsupportedOnCompute" for a scene eacp-canvas draws and the compute canvas
// does not (a stroke at most a pixel wide, or a gradient the kernel refuses).
// On the device an error, or a device that is no longer valid, ends the run
// at once with exit code 3.

#include "Common.h"
#include "ComputeCommon.h"

#include <eacp/CanvasGPU/ComputeCanvas.h>
#include <eacp/GPU/Shader/Dxc.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>

using namespace CanvasTesting;

namespace
{
std::uint64_t hashOfBytes(const Scene& scene, const Vector<std::uint8_t>& bytes)
{
    auto hash = std::uint64_t {14695981039346656037ull};

    auto add = [&](std::uint8_t byte)
    {
        hash ^= byte;
        hash *= 1099511628211ull;
    };

    for (auto value: {scene.width, scene.height})
        for (auto i = 0; i < 4; ++i)
            add((std::uint8_t) (value >> (8 * i)));

    for (auto value: bytes)
        add(value);

    return hash;
}

struct Drawn
{
    bool supported = false;
    Vector<std::uint8_t> bytes;
    CanvasGPU::CoverageStatistics stats;
};

Drawn drawOn(const Scene& scene,
             const Records& records,
             CanvasGPU::Backend backend,
             const CanvasGPU::CoverageLimits& limits)
{
    if (isColorFormat(scene.format))
    {
        auto canvas = CanvasGPU::ComputeColorCanvas {
            scene.width, scene.height, backend, limits};

        if (!replayOn(canvas, scene, records))
            return {};

        auto bytes = bytesOf(canvas.getBitmap());
        return {true, std::move(bytes), canvas.statistics()};
    }

    auto canvas =
        CanvasGPU::ComputeCanvas {scene.width, scene.height, backend, limits};

    if (!replayOn(canvas, scene, records))
        return {};

    auto bytes = bytesOf(canvas.getMask());
    return {true, std::move(bytes), canvas.statistics()};
}
} // namespace

int main(int argc, char* argv[])
{
    if (argc < 4 || argc % 2 != 0)
    {
        std::fprintf(stderr,
                     "usage: CanvasComputeReplay executor|device scenes.txt "
                     "records.bin ...\n");
        return 2;
    }

    CanvasComputeCommon::requireWarpForBasicRenderDriver();

    auto useDevice = std::string_view {argv[1]} == "device";
    auto backend =
        useDevice ? CanvasGPU::Backend::device : CanvasGPU::Backend::executor;

    if (auto dxc = getEnv("EACP_CANVAS_DXC_DIRECTORY"))
        GPU::Dxc::setOptions(
            {.enabled = true, .locateLibrary = [dxc] { return FilePath {*dxc}; }});

    if (useDevice && !CanvasGPU::ComputeCanvas::hasDevice())
    {
        std::fprintf(stderr, "no GPU device\n");
        return 1;
    }

    if (useDevice)
    {
        CanvasComputeCommon::requireAdapter();
        CanvasComputeCommon::requireSameDevice("start");
    }

    std::printf("# backend %s adapter %s\n",
                argv[1],
                useDevice ? CanvasGPU::ComputeCanvas::deviceName().c_str() : "-");

    auto computeTime = 0.0;
    auto limits = CanvasGPU::CoverageLimits {};

    if (auto fuel = getEnv("EACP_CANVAS_THREAD_FUEL"))
        limits.threadFuel = std::atoll(fuel->c_str());

    if (auto fuel = getEnv("EACP_CANVAS_SUBMISSION_FUEL"))
        limits.submissionFuel = std::atoll(fuel->c_str());

    auto total = CanvasGPU::CoverageStatistics {};
    auto longestScene = std::string {};

    for (auto arg = 2; arg + 1 < argc; arg += 2)
    {
        auto scenes = readScenes(FilePath {argv[arg]});
        auto records = readRecords(FilePath {argv[arg + 1]});

        for (const auto& scene: scenes)
        {
            auto expected = replayBytes(scene, records);

            if (!expected)
            {
                std::printf("%s unsupported\n", scene.name.c_str());
                continue;
            }

            if (scene.width > CanvasGPU::ComputeCanvas::largestWidth)
            {
                std::printf("%s tooWide\n", scene.name.c_str());
                continue;
            }

            const auto& [wanted, channels] = *expected;
            auto started = std::chrono::steady_clock::now();
            auto drawn = Drawn {};

            try
            {
                drawn = drawOn(scene, records, backend, limits);
            }
            catch (const std::exception& error)
            {
                std::printf("%s error %s\n", scene.name.c_str(), error.what());
                std::fflush(stdout);

                if (useDevice)
                    CanvasComputeCommon::stopOnDeviceFailure(scene.name,
                                                             error.what());

                continue;
            }

            if (useDevice)
                CanvasComputeCommon::requireSameDevice(scene.name);

            if (!drawn.supported)
            {
                std::printf("%s unsupportedOnCompute\n", scene.name.c_str());
                continue;
            }

            auto sceneTime = std::chrono::duration<double>(
                                 std::chrono::steady_clock::now() - started)
                                 .count();
            computeTime += sceneTime;

            const auto& stats = drawn.stats;
            total.submissions += stats.submissions;
            total.largestGrant = std::max(total.largestGrant, stats.largestGrant);
            total.largestThreadUsed =
                std::max(total.largestThreadUsed, stats.largestThreadUsed);
            total.largestSubmissionBound =
                std::max(total.largestSubmissionBound, stats.largestSubmissionBound);
            total.largestSubmissionUsed =
                std::max(total.largestSubmissionUsed, stats.largestSubmissionUsed);

            if (stats.longestSubmission > total.longestSubmission)
            {
                total.longestSubmission = stats.longestSubmission;
                total.longestSubmissionUsed = stats.longestSubmissionUsed;
                longestScene = scene.name;
            }

            if (sceneTime > 0.25)
                std::fprintf(stderr,
                             "slow %s %.2f s, %d submissions, longest %.1f ms "
                             "spending %lld\n",
                             scene.name.c_str(),
                             sceneTime,
                             stats.submissions,
                             1000 * stats.longestSubmission,
                             (long long) stats.longestSubmissionUsed);

            auto differing = 0;
            auto firstX = -1;
            auto firstRow = -1;

            for (auto pixel = 0; pixel < scene.width * scene.height; ++pixel)
            {
                auto same = true;

                for (auto c = pixel * channels; c < (pixel + 1) * channels; ++c)
                    same = same && drawn.bytes[c] == wanted[c];

                if (!same && differing++ == 0)
                {
                    firstX = pixel % scene.width;
                    firstRow = scene.height - 1 - pixel / scene.width;
                }
            }

            std::printf("%s %d %d %016llx %d %d %d\n",
                        scene.name.c_str(),
                        scene.width,
                        scene.height,
                        (unsigned long long) hashOfBytes(scene, drawn.bytes),
                        differing,
                        firstX,
                        firstRow);
            std::fflush(stdout);
        }
    }

    std::fprintf(stderr,
                 "coverage: %d submissions; per thread granted at most %lld, "
                 "spent at most %lld; per submission bound at most %lld, spent "
                 "at most %lld; longest submission %.1f ms spending %lld (%s)\n",
                 total.submissions,
                 (long long) total.largestGrant,
                 (long long) total.largestThreadUsed,
                 (long long) total.largestSubmissionBound,
                 (long long) total.largestSubmissionUsed,
                 1000 * total.longestSubmission,
                 (long long) total.longestSubmissionUsed,
                 longestScene.c_str());

    auto dxc = GPU::Dxc::status();
    std::fprintf(stderr,
                 "compute canvas time %.2f s, DXC %s %s %s\n",
                 computeTime,
                 std::string {GPU::Dxc::stateName(dxc.state)}.c_str(),
                 dxc.version.c_str(),
                 dxc.error.c_str());
    return 0;
}
