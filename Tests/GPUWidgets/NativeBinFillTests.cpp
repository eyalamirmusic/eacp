#include "BaselineExecutor.h"
#include "CpuPathKernels.h"
#include "PathScenes.h"

#include <NanoTest/NanoTest.h>

#include <array>
#include <bit>
#include <cstring>
#include <string>

using namespace nano;
using namespace eacp;
using namespace eacp::GPUWidgets;
using namespace eacp::GPU::CpuCompute;

namespace NativeBinFillTests
{

// The generated BinKernel in fillMode against the interpreter. Which place of its
// tile's run a segment takes is up to the order the tile's counter was reached in,
// so a run is compared as a set.

namespace
{
using cpu::UInts;
using Entry = std::array<std::uint32_t, 4>;
using Entries = Vector<Entry>;

constexpr auto tailLength = 5;

struct Lengths
{
    int cells = 0;
    int tileCounts = 0;
    int tileOffsets = 0;
    int entryWords = 0;
};

struct Filled
{
    explicit Filled(const cpu::Scene& scene)
        : cells(cpu::uintsOf(scene.cells, cpu::untouched))
        , tileCounts(cpu::uintsOf(scene.tileSlots(), 0u))
        , entries(cpu::uintsOf(4 * (scene.entries + tailLength), cpu::untouched))
    {
    }

    Entry entryAt(int place) const
    {
        auto entry = Entry {};
        std::memcpy(entry.data(), entries.data() + 4 * place, sizeof(entry));
        return entry;
    }

    Entries entriesIn(int begin, int end) const
    {
        auto found = Entries {};

        for (auto place = begin; place < end; ++place)
            found.add(entryAt(place));

        std::ranges::sort(found);
        return found;
    }

    UInts cells;
    UInts tileCounts;
    UInts entries;
};

struct Filling
{
    explicit Filling(const cpu::NamedScene& named)
        : name(named.name)
        , scene(cpu::gather(named.entries()))
        , offsets(cpu::uintsOf(scene.tileSlots(), 0u))
        , whole {scene.cells,
                 scene.tileSlots(),
                 scene.tileSlots(),
                 4 * (scene.entries + tailLength)}
    {
        check(!interpreted.usesNativeKernel());
        check(generated.usesNativeKernel());
        check(baseline.usesNativeKernel());
        countTiles();
    }

    // Leaves each tile's first place in `offsets`.
    void countTiles()
    {
        auto counted = Filled {scene};
        kernel.mode = BinKernel::countMode;
        check(interpreted.dispatch(bindingsTo(counted, whole), segmentCount()));

        auto running = std::uint32_t {0};

        for (auto tile = 0; tile < offsets.size(); ++tile)
        {
            offsets[tile] = running;
            running += counted.tileCounts[tile];
        }

        entryCount = (int) running;
        kernel.mode = BinKernel::fillMode;
        kernel.entryCapacity = running;
    }

    int segmentCount() const { return scene.segmentCount(); }

    Bindings bindingsTo(Filled& output, const Lengths& lengths)
    {
        kernel.pathCount = scene.paths;

        auto leading = [](UInts& values, int length)
        { return std::span {values.data(), (std::size_t) length}; };

        auto entries = std::span {std::bit_cast<float*>(output.entries.data()),
                                  (std::size_t) lengths.entryWords};

        auto bindings = Bindings {};
        bindings.set(kernel.segments, scene.segments);
        bindings.set(kernel.records, scene.records);
        bindings.set(kernel.pathStarts, scene.segmentStarts);
        bindings.set(kernel.cells, leading(output.cells, lengths.cells));
        bindings.set(kernel.tileCounts,
                     leading(output.tileCounts, lengths.tileCounts));
        bindings.set(kernel.tileOffsets, leading(offsets, lengths.tileOffsets));
        bindings.set(kernel.tileSegments, entries);
        return bindings;
    }

    Filled run(Executor& executor, const Lengths& lengths)
    {
        auto output = Filled {scene};
        check(executor.dispatch(bindingsTo(output, lengths), segmentCount()));
        return output;
    }

    // Every place below `capacity` holds one of its tile's segments, none of them
    // twice more than the tile has it, and the places from there on nothing.
    void expectRuns(const Filled& output,
                    const Filled& expected,
                    int capacity,
                    const std::string& what) const
    {
        auto wrongRuns = 0;

        for (auto tile = 0; tile < offsets.size(); ++tile)
        {
            auto begin = (int) offsets[tile];
            auto end =
                tile + 1 < offsets.size() ? (int) offsets[tile + 1] : entryCount;
            auto last = std::max(begin, std::min(end, capacity));

            wrongRuns += std::ranges::includes(expected.entriesIn(begin, end),
                                               output.entriesIn(begin, last))
                             ? 0
                             : 1;
        }

        check(wrongRuns == 0, what + ": every tile holds its own segments");
        expectUntouchedFrom(output, 4 * std::min(capacity, entryCount), what);
    }

    void expectUntouchedFrom(const Filled& output,
                             int word,
                             const std::string& what) const
    {
        auto rest = std::span {output.entries}.subspan((std::size_t) word);
        check(std::ranges::all_of(
                  rest, [](auto value) { return value == cpu::untouched; }),
              what + ": nothing past the end");
    }

    std::string name;
    cpu::Scene scene;
    UInts offsets;
    Lengths whole;
    int entryCount = 0;
    BinKernel kernel;
    CpuComputeTests::InterpretedExecutor interpreted {kernel};
    Executor generated {kernel};
    CpuComputeTests::BaselineExecutor baseline {kernel};
};
} // namespace

auto tScenes = test("NativeBinFill/everyTileOfEverySceneHoldsItsSegments") = []
{
    for (const auto& named: cpu::scenes)
    {
        auto filling = Filling {named};
        auto expected = filling.run(filling.interpreted, filling.whole);
        check(filling.entryCount > 0);

        auto expectSame = [&](Executor& native, const std::string& what)
        {
            auto output = filling.run(native, filling.whole);
            cpu::expectSame(output.tileCounts, expected.tileCounts, what);
            cpu::expectSame(output.cells, expected.cells, what);
            filling.expectRuns(output, expected, filling.entryCount, what);
        };

        expectSame(filling.generated, filling.name);
        expectSame(filling.baseline, "baseline " + filling.name);
    }
};

auto tCapacity = test("NativeBinFill/entriesPastTheCapacityAreDropped") = []
{
    auto filling = Filling {cpu::scenes[0]};
    auto expected = filling.run(filling.interpreted, filling.whole);
    auto count = filling.entryCount;

    for (auto capacity: {0, 1, 7, count / 3, count / 2, count - 1, count + 1})
    {
        filling.kernel.entryCapacity = (std::uint32_t) capacity;
        auto output = filling.run(filling.generated, filling.whole);
        auto what = "capacity " + std::to_string(capacity);

        cpu::expectSame(output.tileCounts, expected.tileCounts, what);
        filling.expectRuns(output, expected, capacity, what);
    }
};

auto tShortEntries = test("NativeBinFill/entriesPastTheSlotAreDropped") = []
{
    auto filling = Filling {cpu::scenes[0]};
    auto expected = filling.run(filling.interpreted, filling.whole);
    auto count = filling.entryCount;

    // Also ends inside an entry, whose leading words are then stored.
    for (auto words: {1, 2, 4, 4 * (count / 2), 4 * (count / 2) + 3, 4 * count - 1})
    {
        auto lengths = filling.whole;
        lengths.entryWords = words;

        auto output = filling.run(filling.generated, lengths);
        auto what = "entries of " + std::to_string(words) + " words";
        cpu::expectSame(output.tileCounts, expected.tileCounts, what);
        filling.expectUntouchedFrom(output, words, what);

        for (auto word = words / 4 * 4; word < words; ++word)
            check(output.entries[word] != cpu::untouched, what);

        for (auto word = words / 4 * 4; word < filling.whole.entryWords; ++word)
            output.entries[word] = cpu::untouched;

        filling.expectRuns(output, expected, words / 4, what);
    }
};

auto tShortTiles = test("NativeBinFill/shortTileBuffersMatch") = []
{
    auto filling = Filling {cpu::scenes[0]};

    auto expectSameCounts = [&](const Lengths& lengths, const std::string& what)
    {
        auto expected = filling.run(filling.interpreted, lengths);
        auto output = filling.run(filling.generated, lengths);
        cpu::expectSame(output.tileCounts, expected.tileCounts, what);
        filling.expectUntouchedFrom(output, 4 * filling.entryCount, what);
    };

    for (auto length: {0, 1, 5, filling.scene.tiles / 2})
    {
        auto lengths = filling.whole;
        lengths.tileCounts = length;
        expectSameCounts(lengths, "counts of " + std::to_string(length));

        lengths = filling.whole;
        lengths.tileOffsets = length;
        expectSameCounts(lengths, "offsets of " + std::to_string(length));
    }
};

auto tThreads = test("NativeBinFill/partsOnThreadsFillEveryTile") = []
{
    auto filling = Filling {cpu::scenes[1]};
    auto expected = filling.run(filling.interpreted, filling.whole);

    for (auto onThreads: {false, true})
    {
        for (auto parts: {2, 3, 8})
        {
            auto output = Filled {filling.scene};
            auto what = "split in " + std::to_string(parts);

            check(cpu::dispatchInParts(filling.generated,
                                       filling.bindingsTo(output, filling.whole),
                                       filling.segmentCount(),
                                       parts,
                                       onThreads));
            cpu::expectSame(output.tileCounts, expected.tileCounts, what);
            filling.expectRuns(output, expected, filling.entryCount, what);
        }
    }
};
} // namespace NativeBinFillTests
