// CanvasReplay [--diff] scenes.txt records.bin[+more.bin] [more pairs...]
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

// "a.bin+b.bin" merges the records of both, as the fitted tests merge a font's
// zones into the glyph recordings.
Records readMergedRecords(std::string_view files)
{
    auto records = Records {};

    for (const auto& file: Strings::split(files, '+'))
        records.merge(readRecords(FilePath {file}));

    return records;
}

int countZones(const Records& records)
{
    auto zones = 0;

    for (const auto& [name, record]: records)
        zones += name.starts_with("zones/") ? 1 : 0;

    return zones;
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

// Each differing pixel as "  x row ours recorded", its row counted from the
// bottom as scene coordinates are.
void printDiffering(const Mask& mask, const Records& records, const Scene& scene)
{
    const auto& expected = records.at(scene.name).bytes;

    for (auto rowFromTop = 0; rowFromTop < mask.height; ++rowFromTop)
        for (auto x = 0; x < mask.width; ++x)
        {
            auto ours = (int) mask.at(x, rowFromTop);
            auto recorded =
                (int) (std::uint8_t) expected[rowFromTop * mask.width + x];

            if (ours != recorded)
                std::printf("  %d %d %d %d\n",
                            x,
                            mask.height - 1 - rowFromTop,
                            ours,
                            recorded);
        }
}
} // namespace

int main(int argc, char* argv[])
{
    auto showPixels = argc > 1 && std::string_view {argv[1]} == "--diff";
    auto first = showPixels ? 2 : 1;

    if (argc - first < 2 || (argc - first) % 2 != 0)
    {
        std::fprintf(stderr,
                     "usage: CanvasReplay [--diff] scenes.txt records.bin ...\n");
        return 2;
    }

    for (auto arg = first; arg + 1 < argc; arg += 2)
    {
        auto scenes = readScenes(FilePath {argv[arg]});
        auto records = readMergedRecords(argv[arg + 1]);
        std::fprintf(
            stderr, "%s: %d zone records\n", argv[arg + 1], countZones(records));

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

            auto differing = countDiffering(*mask, records, scene);
            std::printf("%s %d %d %016llx %lld\n",
                        scene.name.c_str(),
                        mask->width,
                        mask->height,
                        (unsigned long long) hashPixels(*mask),
                        differing);

            if (showPixels && differing > 0)
                printDiffering(*mask, records, scene);
        }
    }

    return 0;
}
