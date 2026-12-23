// CanvasComputeReplay executor|device scenes.txt records.bin [more pairs...]
//
// Replays every scene with eacp-canvas and with ComputeCanvas on the chosen
// backend, and prints one line per scene: its name, size, an FNV-1a hash of
// the compute canvas's pixels, how many differ from eacp-canvas's and the
// first that does (x and row from the bottom), or "unsupported" / "tooWide".

#include "Common.h"

#include <eacp/CanvasGPU/ComputeCanvas.h>
#include <eacp/GPU/Shader/Dxc.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>

using namespace CanvasTesting;

namespace
{
std::uint64_t hashOfPixels(const Mask& mask)
{
    auto hash = std::uint64_t {14695981039346656037ull};

    auto add = [&](std::uint8_t byte)
    {
        hash ^= byte;
        hash *= 1099511628211ull;
    };

    for (auto value: {mask.width, mask.height})
        for (auto i = 0; i < 4; ++i)
            add((std::uint8_t) (value >> (8 * i)));

    for (auto value: mask.pixels)
        add(value);

    return hash;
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

    auto useDevice = std::string_view {argv[1]} == "device";
    auto backend =
        useDevice ? CanvasGPU::Backend::device : CanvasGPU::Backend::executor;

    if (auto dxc = std::getenv("EACP_CANVAS_DXC_DIRECTORY"))
        GPU::Dxc::setOptions(
            {.enabled = true, .locateLibrary = [dxc] { return FilePath {dxc}; }});

    if (useDevice && !CanvasGPU::ComputeCanvas::hasDevice())
    {
        std::fprintf(stderr, "no GPU device\n");
        return 1;
    }

    std::printf("# backend %s adapter %s\n",
                argv[1],
                useDevice ? CanvasGPU::ComputeCanvas::deviceName().c_str() : "-");

    auto computeTime = 0.0;

    for (auto arg = 2; arg + 1 < argc; arg += 2)
    {
        auto scenes = readScenes(FilePath {argv[arg]});
        auto records = readRecords(FilePath {argv[arg + 1]});

        for (const auto& scene: scenes)
        {
            auto expected = replay(scene, records);

            if (!expected)
            {
                std::printf("%s unsupported\n", scene.name.c_str());
                continue;
            }

            if (scene.width > CanvasGPU::ComputeCanvas::maxWidth)
            {
                std::printf("%s tooWide\n", scene.name.c_str());
                continue;
            }

            auto started = std::chrono::steady_clock::now();
            auto canvas =
                CanvasGPU::ComputeCanvas {scene.width, scene.height, backend};
            replayOn(canvas, scene, records);
            auto mask = canvas.getMask();
            auto sceneTime = std::chrono::duration<double>(
                                 std::chrono::steady_clock::now() - started)
                                 .count();
            computeTime += sceneTime;

            if (sceneTime > 0.25)
                std::fprintf(
                    stderr, "slow %s %.2f s\n", scene.name.c_str(), sceneTime);

            auto differing = 0;
            auto firstX = -1;
            auto firstRow = -1;

            for (auto i = 0; i < mask.pixels.size(); ++i)
                if (mask.pixels[i] != expected->pixels[i])
                {
                    if (differing++ == 0)
                    {
                        firstX = i % mask.width;
                        firstRow = mask.height - 1 - i / mask.width;
                    }
                }

            std::printf("%s %d %d %016llx %d %d %d\n",
                        scene.name.c_str(),
                        mask.width,
                        mask.height,
                        (unsigned long long) hashOfPixels(mask),
                        differing,
                        firstX,
                        firstRow);
            std::fflush(stdout);
        }
    }

    auto dxc = GPU::Dxc::status();
    std::fprintf(stderr,
                 "compute canvas time %.2f s, DXC %s %s %s\n",
                 computeTime,
                 std::string {GPU::Dxc::stateName(dxc.state)}.c_str(),
                 dxc.version.c_str(),
                 dxc.error.c_str());
    return 0;
}
