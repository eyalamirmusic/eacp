// CanvasReplay scenes.txt records.bin [more pairs...]
//
// Replays every scene with eacp-canvas and prints one line per scene: its
// name, size, an FNV-1a hash of the pixels and how many differ from the
// recording (-1 with no record), or "unsupported". Two machines agree when
// their outputs are identical.

#include "Common.h"

#include <cstdio>

using namespace CanvasTesting;

namespace
{
std::uint64_t hashPixels(const Mask& mask)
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

long long
    countDiffering(const Mask& mask, const Records& records, const Scene& scene)
{
    auto found = records.find(scene.name);

    if (found == records.end() || found->second.channels != 1
        || (int) found->second.bytes.size() != mask.pixels.size())
        return -1;

    auto differing = 0ll;

    for (auto i = 0; i < mask.pixels.size(); ++i)
        differing += mask.pixels[i] != (std::uint8_t) found->second.bytes[i] ? 1 : 0;

    return differing;
}
} // namespace

int main(int argc, char* argv[])
{
    if (argc < 3 || argc % 2 == 0)
    {
        std::fprintf(stderr, "usage: CanvasReplay scenes.txt records.bin ...\n");
        return 2;
    }

    for (auto arg = 1; arg + 1 < argc; arg += 2)
    {
        auto scenes = readScenes(FilePath {argv[arg]});
        auto records = readRecords(FilePath {argv[arg + 1]});

        if (scenes.empty())
        {
            std::fprintf(stderr, "no scenes in %s\n", argv[arg]);
            return 1;
        }

        for (const auto& scene: scenes)
        {
            auto mask = replay(scene, records);

            if (!mask)
            {
                std::printf("%s unsupported\n", scene.name.c_str());
                continue;
            }

            std::printf("%s %d %d %016llx %lld\n",
                        scene.name.c_str(),
                        mask->width,
                        mask->height,
                        (unsigned long long) hashPixels(*mask),
                        countDiffering(*mask, records, scene));
        }
    }

    return 0;
}
