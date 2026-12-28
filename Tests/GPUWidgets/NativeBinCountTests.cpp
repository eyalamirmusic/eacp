#include "BaselineExecutor.h"
#include "CpuPathKernels.h"
#include "NativeBinCount.h"
#include "PathScenes.h"

#include <NanoTest/NanoTest.h>

#include <bit>
#include <initializer_list>
#include <limits>
#include <string>

using namespace nano;
using namespace eacp;
using namespace eacp::GPUWidgets;
using namespace eacp::GPU::CpuCompute;

namespace NativeBinCountTests
{

// The hand-written native count pass, and the generated BinKernel in countMode,
// against the interpreter, bit for bit.

namespace
{
using cpu::UInts;
using Limits = std::numeric_limits<float>;

constexpr auto tailLength = 5;

struct Input
{
    Vector<float> segments;
    Vector<float> records;
    Vector<float> pathStarts;
    int pathCount = 0;
    int cells = 0;
    int tiles = 0;

    int segmentCount() const { return segments.size() / 4; }
};

struct Output
{
    explicit Output(const Input& input)
        : cells(cpu::uintsOf(input.cells + tailLength, cpu::untouched))
        , tileCounts(cpu::uintsOf(input.tiles + tailLength, cpu::untouched))
        , tileOffsets(cpu::uintsOf(input.tiles + tailLength, cpu::untouched))
        , tileSegments(cpu::uintsOf(4 * tailLength, cpu::untouched))
    {
    }

    UInts cells;
    UInts tileCounts;
    UInts tileOffsets;
    UInts tileSegments;
};

void expectSame(const Output& native,
                const Output& interpreted,
                const std::string& what)
{
    cpu::expectSame(native.cells, interpreted.cells, what + " cells");
    cpu::expectSame(native.tileCounts, interpreted.tileCounts, what + " counts");
    cpu::expectSame(native.tileOffsets, interpreted.tileOffsets, what + " offsets");
    cpu::expectSame(
        native.tileSegments, interpreted.tileSegments, what + " segments");
}

struct Binning
{
    Binning()
    {
        handWritten.setNativeKernel(CpuComputeTests::nativeBinCount);
        check(!interpreted.usesNativeKernel());
#if EACP_GENERATED_KERNELS
        check(generated.usesNativeKernel());
        check(baseline.usesNativeKernel());
#endif
    }

    // Calls body(executor, name) for the hand-written kernel and each generated
    // tier.
    template <typename Body>
    void forEachNative(const Body& body)
    {
        body(handWritten, "hand-written ");
#if EACP_GENERATED_KERNELS
        body(generated, "generated ");
        body(baseline, "baseline ");
#endif
    }

    Bindings bindingsTo(const Input& input, Output& output)
    {
        kernel.mode = BinKernel::countMode;
        kernel.entryCapacity = (std::uint32_t) tailLength;
        kernel.pathCount = input.pathCount;

        auto entries =
            std::span {std::bit_cast<float*>(output.tileSegments.data()),
                       static_cast<std::size_t>(output.tileSegments.size())};

        auto bindings = Bindings {};
        bindings.set(kernel.segments, input.segments);
        bindings.set(kernel.records, input.records);
        bindings.set(kernel.pathStarts, input.pathStarts);
        bindings.set(kernel.cells, output.cells);
        bindings.set(kernel.tileCounts, output.tileCounts);
        bindings.set(kernel.tileOffsets, output.tileOffsets);
        bindings.set(kernel.tileSegments, entries);
        return bindings;
    }

    Output run(Executor& executor, const Input& input, int count)
    {
        auto output = Output {input};
        check(executor.dispatch(bindingsTo(input, output), count));
        return output;
    }

    // Returns the interpreter's output, once each native one has been held to it.
    Output runBoth(const Input& input, int count, const std::string& what)
    {
        auto expected = run(interpreted, input, count);

        forEachNative(
            [&](Executor& native, const std::string& name)
            { expectSame(run(native, input, count), expected, name + what); });

        return expected;
    }

    Output runBoth(const Input& input, const std::string& what)
    {
        return runBoth(input, input.segmentCount(), what);
    }

    BinKernel kernel;
    CpuComputeTests::InterpretedExecutor interpreted {kernel};
    Executor handWritten {kernel};
    Executor generated {kernel};
    CpuComputeTests::BaselineExecutor baseline {kernel};
};

Input inputOf(const cpu::Scene& scene)
{
    return {scene.segments,
            scene.records,
            scene.segmentStarts,
            scene.paths,
            scene.cells,
            scene.tileSlots()};
}

Input sceneInput(const cpu::NamedScene& named)
{
    return inputOf(cpu::gather(named.entries()));
}

// One path of 100 by 70 pixels, which is 7 tiles by 5.
Input onePath(const Vector<float>& segments)
{
    auto input = Input {};
    input.segments = segments;
    input.records = {0.f, 100.f, 70.f, 0.f, 0.f, 0.f, 0.f, 0.f};
    input.pathStarts = {0.f, (float) input.segmentCount()};
    input.pathCount = 1;
    input.cells = 7 * 70;
    input.tiles = 7 * 5 + 1;
    return input;
}

// Every segment whose four coordinates are each one of `values`.
Input everySegmentOf(std::initializer_list<float> values)
{
    auto segments = Vector<float> {};

    for (auto x0: values)
        for (auto y0: values)
            for (auto x1: values)
                for (auto y1: values)
                    for (auto value: {x0, y0, x1, y1})
                        segments.add(value);

    return onePath(segments);
}

bool anyBinned(const Output& output)
{
    return std::ranges::any_of(output.tileCounts,
                               [](auto count) { return count != cpu::untouched; });
}

Vector<float> firstOf(const Vector<float>& values, int count)
{
    auto first = values;
    first.resize(count);
    return first;
}
} // namespace

auto tScenes = test("NativeBinCount/everySceneMatchesTheInterpreter") = []
{
    auto binning = Binning {};

    for (const auto& named: cpu::scenes)
        check(anyBinned(binning.runBoth(sceneInput(named), named.name)));
};

auto tCounts = test("NativeBinCount/everySegmentCountMatches") = []
{
    auto binning = Binning {};
    auto input = sceneInput(cpu::scenes[0]);

    // One either side of 4, 8 and 16 lanes, and of a 64-thread group.
    for (auto count: {0, 1, 2, 3, 4, 5, 7, 8, 9, 15, 16, 17, 63, 64, 65})
        binning.runBoth(input, count, "segments " + std::to_string(count));

    // Threads past the segments read zeroes.
    binning.runBoth(input, input.segmentCount() + 70, "more threads than segments");
};

auto tShapes = test("NativeBinCount/everyDirectionInAndOutOfThePathMatches") = []
{
    auto binning = Binning {};

    // Tile edges, pixel edges and the path's own edges, inside and outside it.
    auto input = everySegmentOf({-0.f,
                                 0.f,
                                 -40.f,
                                 -0.25f,
                                 0.5f,
                                 15.999f,
                                 16.f,
                                 33.3f,
                                 70.f,
                                 96.f,
                                 100.f,
                                 1000.f});

    check(anyBinned(binning.runBoth(input, "directions")));
};

auto tSpecial = test("NativeBinCount/specialCoordinatesMatch") = []
{
    auto binning = Binning {};

    auto input = everySegmentOf({0.f,
                                 -0.f,
                                 20.f,
                                 -20.f,
                                 Limits::quiet_NaN(),
                                 -Limits::quiet_NaN(),
                                 Limits::signaling_NaN(),
                                 Limits::infinity(),
                                 -Limits::infinity(),
                                 Limits::denorm_min(),
                                 Limits::max(),
                                 Limits::lowest()});

    check(anyBinned(binning.runBoth(input, "special coordinates")));
};

auto tSpecialRecords = test("NativeBinCount/specialRecordsMatch") = []
{
    auto binning = Binning {};

    for (auto special: {Limits::quiet_NaN(), Limits::infinity(), -3.f, 0.f, 1e6f})
    {
        for (auto field = 0; field < 4; ++field)
        {
            auto input = everySegmentOf({-5.f, 0.f, 20.f, 47.5f, 90.f});
            input.records[field] = special;
            binning.runBoth(input,
                            "record " + std::to_string(field) + " of "
                                + std::to_string(special));
        }
    }
};

auto tShortInputs = test("NativeBinCount/shortInputBuffersMatch") = []
{
    auto binning = Binning {};
    auto whole = sceneInput(cpu::scenes[0]);
    auto count = whole.segmentCount();

    // Ends inside a segment as well as between two.
    for (auto length: {0, 1, 2, 3, 4, 5, 16, 17, 4 * count - 7, 4 * count - 1})
    {
        auto input = whole;
        input.segments = firstOf(whole.segments, length);
        binning.runBoth(input, count, "segments of " + std::to_string(length));
    }

    for (auto length = 0; length < whole.records.size(); ++length)
    {
        auto input = whole;
        input.records = firstOf(whole.records, length);
        binning.runBoth(input, "records of " + std::to_string(length));
    }

    for (auto length = 0; length < whole.pathStarts.size(); ++length)
    {
        auto input = whole;
        input.pathStarts = firstOf(whole.pathStarts, length);
        binning.runBoth(input, "starts of " + std::to_string(length));
    }
};

auto tShortOutputs = test("NativeBinCount/shortOutputBuffersMatch") = []
{
    auto binning = Binning {};

    for (auto length: {1, 2, 5, 100, 1000})
    {
        auto input = sceneInput(cpu::scenes[0]);
        input.cells = length;
        binning.runBoth(input, "cells of " + std::to_string(length));

        input = sceneInput(cpu::scenes[0]);
        input.tiles = length;
        binning.runBoth(input, "tiles of " + std::to_string(length));
    }
};

auto tAddsPastTheSlot = test("NativeBinCount/addsPastTheSlotAreDropped") = []
{
    auto input = sceneInput(cpu::scenes[0]);
    auto count = input.segmentCount();

    auto binning = Binning {};
    auto whole = binning.run(binning.interpreted, input, count);
    auto cellBound = input.cells / 2;
    auto tileBound = input.tiles / 2;

    for (auto i = cellBound; i < whole.cells.size(); ++i)
        whole.cells[i] = cpu::untouched;

    for (auto i = tileBound; i < whole.tileCounts.size(); ++i)
        whole.tileCounts[i] = cpu::untouched;

    auto leading = [](UInts& values, int bound)
    { return std::span {values.data(), (std::size_t) bound}; };

    binning.forEachNative(
        [&](Executor& native, const std::string& name)
        {
            auto output = Output {input};
            auto bindings = binning.bindingsTo(input, output);
            bindings.set(binning.kernel.cells, leading(output.cells, cellBound));
            bindings.set(binning.kernel.tileCounts,
                         leading(output.tileCounts, tileBound));

            check(native.dispatch(bindings, count));
            expectSame(output, whole, name + "bounded");
        });
};

auto tSplit = test("NativeBinCount/splitDispatchesAddUpToOne") = []
{
    auto binning = Binning {};
    auto input = sceneInput(cpu::scenes[1]);
    auto count = input.segmentCount();
    auto whole = binning.runBoth(input, "whole");

    for (auto onThreads: {false, true})
    {
        for (auto parts: {2, 3, 8})
        {
            binning.forEachNative(
                [&](Executor& native, const std::string& name)
                {
                    auto output = Output {input};
                    check(cpu::dispatchInParts(native,
                                               binning.bindingsTo(input, output),
                                               count,
                                               parts,
                                               onThreads));
                    expectSame(
                        output, whole, name + "split in " + std::to_string(parts));
                });
        }
    }
};

auto tRange = test("NativeBinCount/aRangeOfGroupsMatches") = []
{
    auto binning = Binning {};
    auto input = sceneInput(cpu::scenes[1]);

    auto runSecondGroup = [&](Executor& executor)
    {
        auto output = Output {input};
        auto bindings = binning.bindingsTo(input, output);
        auto prepared = executor.prepareDispatch(bindings, input.segmentCount());
        auto workspace = Workspace {executor.plan()};

        check(prepared.groupCount() > 2);
        check(executor.dispatchGroups(prepared, 1, 1, workspace));
        return output;
    };

    auto expected = runSecondGroup(binning.interpreted);
    check(anyBinned(expected));

    binning.forEachNative(
        [&](Executor& native, const std::string& name)
        { expectSame(runSecondGroup(native), expected, name + "second group"); });
};
} // namespace NativeBinCountTests
