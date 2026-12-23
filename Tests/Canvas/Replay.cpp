// CanvasReplay [--diff | --outlines | --outline name] scenes.txt
// records.bin[+more.bin] [more pairs...]
//
// Replays every scene with eacp-canvas and prints one line per scene: its
// name, size, an FNV-1a hash of the pixels and how many differ from the
// recording (-1 with no record), or "unsupported". Two machines agree when
// their outputs are identical. --outlines compares the stroke and dash
// outlines the scenes recorded instead; --outline also prints the named one.

#include "Common.h"

#include <cstdio>

using namespace CanvasTesting;

namespace
{
std::uint64_t hashPixels(int width, int height, const Vector<std::uint8_t>& bytes)
{
    auto hash = std::uint64_t {14695981039346656037ull};

    auto add = [&](std::uint8_t byte)
    {
        hash ^= byte;
        hash *= 1099511628211ull;
    };

    for (auto value: {width, height})
        for (auto i = 0; i < 4; ++i)
            add((std::uint8_t) (value >> (8 * i)));

    for (auto value: bytes)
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

const Record* recordFor(const Vector<std::uint8_t>& bytes,
                        int channels,
                        const Records& records,
                        const Scene& scene)
{
    auto found = records.find(scene.name);

    if (found == records.end() || found->second.channels != channels
        || found->second.bytes.size() != bytes.size())
        return nullptr;

    return &found->second;
}

bool pixelDiffers(const Vector<std::uint8_t>& bytes,
                  const Record& record,
                  int pixel,
                  int channels)
{
    for (auto c = pixel * channels; c < (pixel + 1) * channels; ++c)
        if (bytes[c] != (std::uint8_t) record.bytes[c])
            return true;

    return false;
}

std::string channelsText(const std::uint8_t* bytes, int channels)
{
    auto text = std::string {};

    for (auto c = 0; c < channels; ++c)
        text += (c == 0 ? "" : ",") + std::to_string((int) bytes[c]);

    return text;
}

// Each differing pixel as "  x row ours recorded", its row counted from the
// bottom as scene coordinates are; colour pixels as r,g,b,a.
void printDiffering(const Vector<std::uint8_t>& bytes,
                    int channels,
                    const Record& record,
                    const Scene& scene)
{
    for (auto rowFromTop = 0; rowFromTop < scene.height; ++rowFromTop)
        for (auto x = 0; x < scene.width; ++x)
        {
            auto pixel = rowFromTop * scene.width + x;

            if (!pixelDiffers(bytes, record, pixel, channels))
                continue;

            auto recorded = (const std::uint8_t*) record.bytes.data();
            std::printf(
                "  %d %d %s %s\n",
                x,
                scene.height - 1 - rowFromTop,
                channelsText(bytes.data() + pixel * channels, channels).c_str(),
                channelsText(recorded + pixel * channels, channels).c_str());
        }
}
std::string printedOutline;

void printPath(const Path& path)
{
    static constexpr const char* names[] = {"m", "l", "q", "c", "z"};
    static constexpr int counts[] = {1, 1, 2, 3, 0};

    for (const auto& element: path.getElements())
    {
        auto verb = (int) element.verb;
        std::printf("  %s", names[verb]);

        for (auto i = 0; i < counts[verb]; ++i)
            std::printf(" %.17g %.17g", element.points[i].x, element.points[i].y);

        std::printf("\n");
    }
}

// Each outline record against eacp-canvas's outline: "name same|differs
// distance", or "name missing".
void printOutlines(const Scene& scene, const Records& records)
{
    forEachOutline(scene,
                   [&](const std::string& name, const Path& ours)
                   {
                       auto found = records.find(name);

                       if (found == records.end() || found->second.width != 0)
                       {
                           std::printf("%s missing\n", name.c_str());
                           return;
                       }

                       auto comparison =
                           compareOutlines(ours, parsePath(found->second.bytes));
                       std::printf("%s %s %.6g\n",
                                   name.c_str(),
                                   comparison.sameElements ? "same" : "differs",
                                   comparison.largestDistance);

                       if (name == printedOutline)
                           printPath(ours);
                   });
}
} // namespace

int main(int argc, char* argv[])
{
    auto option = std::string_view {argc > 1 ? argv[1] : ""};
    auto showPixels = option == "--diff";
    auto showOutlines = option == "--outlines" || option == "--outline";
    auto first = showPixels || showOutlines ? 2 : 1;

    if (option == "--outline" && argc > 2)
    {
        printedOutline = argv[2];
        first = 3;
    }

    if (argc - first < 2 || (argc - first) % 2 != 0)
    {
        std::fprintf(
            stderr,
            "usage: CanvasReplay [--diff | --outlines] scenes.txt records.bin ...\n");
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

        if (showOutlines)
        {
            for (const auto& scene: scenes)
                printOutlines(scene, records);

            continue;
        }

        for (const auto& scene: scenes)
        {
            auto replayed = replayBytes(scene, records);

            if (!replayed)
            {
                std::printf("%s unsupported\n", scene.name.c_str());
                continue;
            }

            const auto& [bytes, channels] = *replayed;
            const auto* record = recordFor(bytes, channels, records, scene);
            auto differing = -1ll;

            if (record != nullptr)
            {
                differing = 0;

                for (auto pixel = 0; pixel < scene.width * scene.height; ++pixel)
                    differing +=
                        pixelDiffers(bytes, *record, pixel, channels) ? 1 : 0;
            }

            std::printf(
                "%s %d %d %016llx %lld\n",
                scene.name.c_str(),
                scene.width,
                scene.height,
                (unsigned long long) hashPixels(scene.width, scene.height, bytes),
                differing);

            if (showPixels && differing > 0)
                printDiffering(bytes, channels, *record, scene);
        }
    }

    return 0;
}
