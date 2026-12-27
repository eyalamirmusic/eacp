#include "Common.h"
#include "ControlFlowKernels.h"
#include "InterpretedExecutor.h"
#include "NativeBinCount.h"
#include "NativeCrossfade.h"
#include "NativeSmooth.h"
#include "StreamKernels.h"

#include <eacp/Core/App/Args.h>
#include <eacp/Core/Utils/Time.h>

#if EACP_BENCH_PATHS
#include <eacp/GPUWidgets/GPUWidgets.h>
#include <eacp/GPUWidgets/Path/BinKernels.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <numbers>
#include <string>
#include <string_view>

// The CPU executor against the loop a person would have written instead: the
// same arithmetic in the same order, compiled with the same flags (-O3, no
// multiply-add contraction, no errno), so the two agree bit for bit, but for the
// transcendentals: the executor's are vectorised and the loop's are std::'s, so
// those agree within a tolerance.
//
// The stream kernels are the example apps' own (Apps/GPU/Compute and
// Apps/GPU/AsyncCompute) over a million elements; BinKernel runs over the paths
// Apps/GPU/PathBench times, one path at a time and all of them as one batch.

using namespace eacp;
using namespace eacp::GPU;
using namespace eacp::GPU::CpuCompute;
using namespace CpuComputeTests;

namespace
{
constexpr auto twoPi = 2.0f * std::numbers::pi_v<float>;
constexpr auto streamCount = 1 << 20;
constexpr auto budgetMs = 300.0;

using Floats = Vector<float>;
using UInts = Vector<std::uint32_t>;

volatile std::uint64_t gSink = 0;
auto gMismatches = 0;
auto gFilter = std::string {};
auto gRowsSelected = 0;

bool isSelected(std::string_view name)
{
    auto selected = Strings::contains(name, gFilter);
    gRowsSelected += selected ? 1 : 0;
    return selected;
}

struct Timing
{
    double best = 0.0;
    double median = 0.0;
    int runs = 0;
};

// Every run timed on its own, with whatever the run needs reset beforehand kept
// out of the clock: a binning pass accumulates into its arrays, so each one has
// to start from zeroes it did not pay for. As many runs as fit the budget,
// never fewer than five, and the median is what is reported.
template <typename Prepare, typename Run>
Timing timeRuns(Prepare&& prepare, Run&& run)
{
    prepare();
    run();

    prepare();
    auto stopwatch = Time::Stopwatch {};
    run();
    auto estimate = std::max(stopwatch.elapsedMilliseconds(), 1e-4);
    auto runs = std::clamp((int) (budgetMs / estimate), 5, 2000);

    auto samples = Time::Samples {};

    for (auto i = 0; i < runs; ++i)
    {
        prepare();
        stopwatch.restart();
        run();
        samples.add(stopwatch.elapsedMilliseconds());
    }

    return {samples.minimum(), samples.median(), runs};
}

void noPreparation() {}

void printHeader(const char* what, const char* unit)
{
    Console::print(
        Strings::format("  {:<34} {:>9} | {:>11} {:>11} {:>8} | {:>9} {:>9} | {:>9}",
                        what,
                        unit,
                        "interp ms",
                        "hand ms",
                        "ratio",
                        "interp ns",
                        "hand ns",
                        "footprint"));
}

void printRow(const char* name,
              long long items,
              const Timing& interpreted,
              const Timing& handWritten,
              std::size_t footprint,
              bool same)
{
    auto perItem = [&](double ms) { return ms * 1e6 / (double) items; };

    Console::print(Strings::format(
        "  {:<34} {:9} | {:11.3f} {:11.3f} {:7.2f}x | {:9.2f} {:9.2f} | {:8.1f}K{}",
        name,
        items,
        interpreted.median,
        handWritten.median,
        interpreted.median / handWritten.median,
        perItem(interpreted.median),
        perItem(handWritten.median),
        (double) footprint / 1024.0,
        same ? "" : "   <-- MISMATCH"));

    if (!same)
        ++gMismatches;
}

bool reportIfDifferent(const char* name, int index, std::uint32_t a, std::uint32_t b)
{
    Console::print(Strings::format(
        "  !! {}: first difference at {} (interpreter 0x{:08x}, hand-written 0x{:08x})",
        name,
        index,
        a,
        b));
    return false;
}

bool sameWords(const char* name, const UInts& interpreted, const UInts& handWritten)
{
    for (auto i = 0; i < interpreted.size(); ++i)
        if (interpreted[i] != handWritten[i])
            return reportIfDifferent(name, i, interpreted[i], handWritten[i]);

    return true;
}

bool sameBits(const char* name, const Floats& interpreted, const Floats& handWritten)
{
    return sameWords(name, bitsOf(interpreted), bitsOf(handWritten));
}

// ------------------------------------------------------------- stream kernels

struct ToneKernel final : ComputeKernel
{
    ToneKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto phase = toFloat(i) / sampleRate * frequency * twoPi;
        auto wave = sin(phase) + sin(phase * 2.0f) / 2.0f + sin(phase * 3.0f) / 3.0f;
        write(output, i, wave);
    }

    Uniform<OutputBuffer> output;
    Uniform<Float> frequency;
    Uniform<Float> sampleRate;
    EACP_SHADER(output, frequency, sampleRate)
};

struct MixKernel final : ComputeKernel
{
    MixKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto x = toFloat(i) * scale;
        auto wave = sin(x) * cos(x * 1.7f) + sin(x * 0.3f) * 0.5f;
        auto shaped = wave / (abs(wave) + 1.0f);
        write(output, i, shaped * gain);
    }

    Uniform<OutputBuffer> output;
    Uniform<Float> scale;
    Uniform<Float> gain;
    EACP_SHADER(output, scale, gain)
};

void handTone(float* output, int count, float frequency, float sampleRate)
{
    for (auto i = 0; i < count; ++i)
    {
        auto phase = (float) (std::uint32_t) i / sampleRate * frequency * twoPi;
        output[i] = std::sin(phase) + std::sin(phase * 2.0f) / 2.0f
                    + std::sin(phase * 3.0f) / 3.0f;
    }
}

void handCrossfade(const float* toneA,
                   const float* toneB,
                   float* output,
                   int count,
                   float blend,
                   float gain)
{
    for (auto i = 0; i < count; ++i)
    {
        auto mixed = toneA[i] + (toneB[i] - toneA[i]) * blend;
        auto shaped = mixed / (std::abs(mixed) + 1.0f);
        output[i] = shaped * gain;
    }
}

void handSmooth(const float* input, float* output, int count, std::uint32_t length)
{
    for (auto i = 0u; i < (std::uint32_t) count; ++i)
    {
        auto previous = input[(i + length - 1u) % length];
        auto next = input[(i + 1u) % length];
        output[i] = (previous + input[i] + next) / 3.0f;
    }
}

void handMix(float* output, int count, float scale, float gain)
{
    for (auto i = 0; i < count; ++i)
    {
        auto x = (float) (std::uint32_t) i * scale;
        auto wave = std::sin(x) * std::cos(x * 1.7f) + std::sin(x * 0.3f) * 0.5f;
        auto shaped = wave / (std::abs(wave) + 1.0f);
        output[i] = shaped * gain;
    }
}

// The caller-supplied threads Executor::dispatchGroups is for, as an audio
// host's worker pool would be: made once, outside every timed run, each with a
// workspace of its own, and woken per run to take an equal share of the groups.
// The calling thread takes the first share.
class Crew
{
public:
    Crew(const Executor& executorToRun, int threads)
        : executor(executorToRun)
    {
        workspaces.reserve((std::size_t) threads);

        for (auto k = 0; k < threads; ++k)
            workspaces.create(executor.plan());

        for (auto k = 1; k < threads; ++k)
            workers.create([this, k] { work(k); });
    }

    ~Crew()
    {
        stopping = true;
        generation.fetch_add(1, std::memory_order_release);
        generation.notify_all();

        for (auto& worker: workers)
            worker.join();
    }

    void run(const PreparedDispatch& prepared)
    {
        current = &prepared;
        remaining.store(workers.size(), std::memory_order_relaxed);
        generation.fetch_add(1, std::memory_order_release);
        generation.notify_all();

        runShare(0);

        for (auto left = remaining.load(std::memory_order_acquire); left != 0;
             left = remaining.load(std::memory_order_acquire))
            remaining.wait(left, std::memory_order_acquire);
    }

    std::size_t footprintBytes() const
    {
        return executor.plan().footprintBytes() * workspaces.getSize();
    }

private:
    void work(int share)
    {
        auto seen = std::uint64_t {0};

        while (true)
        {
            generation.wait(seen, std::memory_order_acquire);
            seen = generation.load(std::memory_order_acquire);

            if (stopping)
                return;

            runShare(share);

            if (remaining.fetch_sub(1, std::memory_order_acq_rel) == 1)
                remaining.notify_one();
        }
    }

    void runShare(int share)
    {
        auto threads = (std::int64_t) workspaces.size();
        auto each = (current->groupCount() + threads - 1) / threads;
        executor.dispatchGroups(*current, share * each, each, workspaces[share]);
    }

    const Executor& executor;
    Vector<Workspace> workspaces;
    Vector<eacp::Threads::Thread> workers;
    const PreparedDispatch* current = nullptr;
    std::atomic<std::uint64_t> generation {0};
    std::atomic<int> remaining {0};
    std::atomic<bool> stopping {false};
};

int crewSize()
{
    return std::max(1, eacp::Threads::hardwareConcurrency());
}

// The same kernel with its groups shared over every hardware thread, against
// the same single-threaded hand-written loop.
template <typename Bind, typename Match>
void benchStreamOnThreads(const std::string& name,
                          Executor& executor,
                          Bind&& bind,
                          const Timing& handTime,
                          const Floats& handWritten,
                          Match&& match)
{
    auto threads = crewSize();
    auto interpreted = Floats(streamCount);
    auto bindings = Bindings {};
    bind(bindings, interpreted);

    auto crew = Crew {executor, threads};
    auto crewTime =
        timeRuns(noPreparation,
                 [&] { crew.run(executor.prepareDispatch(bindings, streamCount)); });

    gSink += std::bit_cast<std::uint32_t>(interpreted[streamCount / 3]);

    auto label = Strings::format("{} x{}", name, threads);
    printRow(label.c_str(),
             streamCount,
             crewTime,
             handTime,
             crew.footprintBytes(),
             match(label.c_str(), interpreted, handWritten));
}

// Matches where element i differs by no more than toleranceAt(i).
template <typename Tolerance>
auto matchWithin(Tolerance toleranceAt)
{
    return [toleranceAt](const char* name, const Floats& a, const Floats& b)
    {
        for (auto i = 0; i < a.size(); ++i)
            if (!(std::fabs((double) a[i] - (double) b[i]) <= toleranceAt(i)))
                return reportIfDifferent(name, i, bitsOf(a[i]), bitsOf(b[i]));

        return true;
    };
}

// A null function stands for the registered kernel, which an executor finds.
struct NamedNative
{
    std::string_view label;
    NativeKernel function = nullptr;
};

void useNative(Executor& executor, NativeKernel native, const std::string& name)
{
    if (native != nullptr)
        executor.setNativeKernel(native);

    if (executor.usesNativeKernel())
        return;

    Console::print(Strings::format("  !! {}: no kernel is registered", name));
    ++gMismatches;
}

Vector<NamedNative> crossfadeNatives()
{
    return {{"native", nativeCrossfade},
#if EACP_GENERATED_KERNELS
            {"generated"}
#endif
    };
}

Vector<NamedNative> smoothNatives()
{
    return {{"native", nativeSmooth},
#if EACP_GENERATED_KERNELS
            {"generated"}
#endif
    };
}

// The rows of an executor running `native` in place of the interpreter.
template <typename Kernel, typename Bind, typename Match>
void benchNativeStream(const std::string& name,
                       PlanOptions options,
                       Kernel& kernel,
                       NativeKernel native,
                       Bind&& bind,
                       const Timing& handTime,
                       const Floats& handWritten,
                       Match&& match)
{
    auto executor = Executor {kernel, options};
    useNative(executor, native, name);

    auto output = Floats(streamCount);
    auto bindings = Bindings {};
    bind(bindings, output);

    auto nativeTime =
        timeRuns(noPreparation, [&] { executor.dispatch(bindings, streamCount); });

    gSink += std::bit_cast<std::uint32_t>(output[streamCount / 3]);

    printRow(name.c_str(),
             streamCount,
             nativeTime,
             handTime,
             executor.plan().footprintBytes(),
             match(name.c_str(), output, handWritten));

    if (crewSize() > 1)
        benchStreamOnThreads(name, executor, bind, handTime, handWritten, match);
}

// One stream kernel against its hand-written twin: both write a fresh output
// of the same length, timed, and compared by `match`.
template <typename Kernel, typename Bind, typename Hand, typename Match>
void benchStream(const char* name,
                 PlanOptions options,
                 Kernel& kernel,
                 Bind&& bind,
                 Hand&& hand,
                 Match&& match,
                 const Vector<NamedNative>& natives = {})
{
    if (!isSelected(name))
        return;

    auto executor = InterpretedExecutor {kernel, options};

    if (!executor.isValid())
    {
        Console::print(
            Strings::format("  {:<34} invalid plan: {}", name, executor.reason()));
        ++gMismatches;
        return;
    }

    auto interpreted = Floats(streamCount);
    auto handWritten = Floats(streamCount);

    auto bindings = Bindings {};
    bind(bindings, interpreted);

    auto interpretedTime =
        timeRuns(noPreparation, [&] { executor.dispatch(bindings, streamCount); });
    auto handTime = timeRuns(noPreparation, [&] { hand(handWritten); });

    gSink += std::bit_cast<std::uint32_t>(interpreted[streamCount / 3]);
    gSink += std::bit_cast<std::uint32_t>(handWritten[streamCount / 3]);

    printRow(name,
             streamCount,
             interpretedTime,
             handTime,
             executor.plan().footprintBytes(),
             match(name, interpreted, handWritten));

    if (crewSize() > 1)
        benchStreamOnThreads(name, executor, bind, handTime, handWritten, match);

    for (const auto& native: natives)
        benchNativeStream(Strings::format("{} {}", name, native.label),
                          options,
                          kernel,
                          native.function,
                          bind,
                          handTime,
                          handWritten,
                          match);
}

void benchStreams(PlanOptions options)
{
    Console::print(
        Strings::format("stream kernels, {} elements, batches of up to {} lanes:",
                        streamCount,
                        options.targetBatchLanes));

    if (crewSize() > 1)
        Console::print(
            "(a row ending xN splits the groups over N threads through "
            "dispatchGroups, the threads made outside the timed runs; its "
            "ratio is against the single-threaded loop)");

    Console::print("(a row marked native or generated runs a kernel compiled from "
                   "hand-written or generated C++ in place of the interpreter, its "
                   "times under interp)");

    printHeader("kernel", "elements");

    constexpr auto frequencyA = 440.f;
    constexpr auto frequencyB = 660.f;
    constexpr auto sampleRate = 48000.f;

    auto toneA = Floats(streamCount);
    auto toneB = Floats(streamCount);
    handTone(toneA.data(), streamCount, frequencyA, sampleRate);
    handTone(toneB.data(), streamCount, frequencyB, sampleRate);

    auto tone = ToneKernel {};
    tone.frequency = frequencyA;
    tone.sampleRate = sampleRate;
    benchStream(
        "Compute/ToneKernel",
        options,
        tone,
        [&](Bindings& bindings, Floats& output)
        { bindings.set(tone.output, output); },
        [&](Floats& output)
        { handTone(output.data(), streamCount, frequencyA, sampleRate); },
        matchWithin(
            [&](int i)
            { return toneTolerance((float) i / sampleRate * frequencyA * twoPi); }));

    auto crossfade = CrossfadeKernel {};
    crossfade.blend = 0.3f;
    crossfade.gain = 0.8f;
    benchStream(
        "Compute/CrossfadeKernel",
        options,
        crossfade,
        [&](Bindings& bindings, Floats& output)
        {
            bindings.set(crossfade.toneA, toneA);
            bindings.set(crossfade.toneB, toneB);
            bindings.set(crossfade.output, output);
        },
        [&](Floats& output)
        {
            handCrossfade(
                toneA.data(), toneB.data(), output.data(), streamCount, 0.3f, 0.8f);
        },
        sameBits,
        crossfadeNatives());

    auto blended = Floats(streamCount);
    handCrossfade(
        toneA.data(), toneB.data(), blended.data(), streamCount, 0.3f, 0.8f);

    auto smooth = SmoothKernel {};
    smooth.length = (std::uint32_t) streamCount;
    benchStream(
        "Compute/SmoothKernel",
        options,
        smooth,
        [&](Bindings& bindings, Floats& output)
        {
            bindings.set(smooth.input, blended);
            bindings.set(smooth.output, output);
        },
        [&](Floats& output)
        {
            handSmooth(blended.data(),
                       output.data(),
                       streamCount,
                       (std::uint32_t) streamCount);
        },
        sameBits,
        smoothNatives());

    auto mixKernel = MixKernel {};
    mixKernel.scale = 0.001f;
    mixKernel.gain = 0.9f;
    benchStream(
        "AsyncCompute/MixKernel",
        options,
        mixKernel,
        [&](Bindings& bindings, Floats& output)
        { bindings.set(mixKernel.output, output); },
        [&](Floats& output) { handMix(output.data(), streamCount, 0.001f, 0.9f); },
        matchWithin([](int i) { return mixTolerance((float) i * 0.001f); }));
}

using Halves = Vector<std::uint16_t>;

std::uint32_t scrambled(std::uint32_t value)
{
    value = (value ^ (value >> 16u)) * 2246822519u;
    value = (value ^ (value >> 13u)) * 3266489917u;
    return value ^ (value >> 16u);
}

UInts randomWords(int count, std::uint32_t seed)
{
    auto words = UInts(count);

    for (auto i = 0; i < count; ++i)
        words[i] = scrambled((std::uint32_t) i + seed * 2654435761u);

    return words;
}

// Never exactly low, high or a tie between two whole numbers.
Floats randomFloats(int count, float low, float high, std::uint32_t seed)
{
    auto words = randomWords(count, seed);
    auto values = Floats(count);

    for (auto i = 0; i < count; ++i)
    {
        auto unit = ((float) (words[i] >> 12u) + 0.37f) / (float) (1 << 20);
        values[i] = low + (high - low) * unit;
    }

    return values;
}

struct ExactMatch
{
    bool operator()(const char* name, const Floats& a, const Floats& b) const
    {
        return sameBits(name, a, b);
    }

    bool operator()(const char* name, const UInts& a, const UInts& b) const
    {
        return sameWords(name, a, b);
    }

    bool operator()(const char* name, const Halves& a, const Halves& b) const
    {
        for (auto i = 0; i < a.size(); ++i)
            if (a[i] != b[i])
                return reportIfDifferent(name, i, a[i], b[i]);

        return true;
    }
};

struct TranscendentalMatch
{
    bool operator()(const char* name, const Floats& a, const Floats& b) const
    {
        for (auto i = 0; i < a.size(); ++i)
            if (ulpsBetween(a[i], b[i]) > transcendentalToleranceUlps)
                return reportIfDifferent(name, i, bitsOf(a[i]), bitsOf(b[i]));

        return true;
    }
};

struct RowSize
{
    int outputs = 0;
    long long items = 0;
};

template <typename Element,
          typename Match = ExactMatch,
          typename Kernel,
          typename Bind,
          typename Interpret,
          typename Hand>
void benchOperation(const char* name,
                    RowSize size,
                    Kernel& kernel,
                    Bind&& bind,
                    Interpret&& interpret,
                    Hand&& hand,
                    const Vector<NamedNative>& natives = {})
{
    if (!isSelected(name))
        return;

    auto executor = InterpretedExecutor {kernel};

    if (!executor.isValid())
    {
        Console::print(
            Strings::format("  {:<34} invalid plan: {}", name, executor.reason()));
        ++gMismatches;
        return;
    }

    auto interpreted = Vector<Element>(size.outputs);
    auto handWritten = Vector<Element>(size.outputs);

    auto bindings = Bindings {};
    bind(bindings, interpreted);

    auto interpretedTime =
        timeRuns(noPreparation, [&] { interpret(executor, bindings); });
    auto handTime = timeRuns(noPreparation, [&] { hand(handWritten); });

    gSink += (std::uint64_t) (std::int64_t) interpreted[size.outputs / 3];
    gSink += (std::uint64_t) (std::int64_t) handWritten[size.outputs / 3];

    printRow(name,
             size.items,
             interpretedTime,
             handTime,
             executor.plan().footprintBytes(),
             Match {}(name, interpreted, handWritten));

    for (const auto& native: natives)
    {
        auto label = Strings::format("{} {}", name, native.label);
        auto nativeExecutor = Executor {kernel};
        useNative(nativeExecutor, native.function, label);

        auto nativeTime =
            timeRuns(noPreparation, [&] { interpret(nativeExecutor, bindings); });

        printRow(label.c_str(),
                 size.items,
                 nativeTime,
                 handTime,
                 executor.plan().footprintBytes(),
                 Match {}(label.c_str(), interpreted, handWritten));
    }
}

RowSize elements(int count)
{
    return {count, count};
}

auto dispatchOf(int threads)
{
    return [threads](Executor& executor, const Bindings& bindings)
    { executor.dispatch(bindings, threads); };
}

constexpr auto vectorCount = streamCount / 4;

struct MatrixVectorKernel final : ComputeKernel
{
    MatrixVectorKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, transform * vectors.read4(i));
    }

    Uniform<Float4x4> transform;
    Uniform<InputBuffer> vectors;
    Uniform<OutputBuffer> output;
    EACP_SHADER(transform, vectors, output)
};

void benchMatrixVector()
{
    auto vectors = randomFloats(streamCount, -2.f, 2.f, 1);
    auto matrix = randomFloats(16, -1.f, 1.f, 2);

    auto kernel = MatrixVectorKernel {};

    for (auto k = 0; k < 16; ++k)
        kernel.transform.value[k] = matrix[k];

    benchOperation<float>(
        "Ops/Mat4xVec4",
        elements(streamCount),
        kernel,
        [&](Bindings& bindings, Floats& output)
        {
            bindings.set(kernel.vectors, vectors);
            bindings.set(kernel.output, output);
        },
        dispatchOf(vectorCount),
        [&](Floats& output)
        {
            const auto* m = matrix.data();

            for (auto i = 0; i < vectorCount; ++i)
            {
                const auto* v = vectors.data() + i * 4;

                for (auto row = 0; row < 4; ++row)
                    output[i * 4 + row] = m[row] * v[0] + m[4 + row] * v[1]
                                          + m[8 + row] * v[2] + m[12 + row] * v[3];
            }
        });
}

struct DotNormalizeKernel final : ComputeKernel
{
    DotNormalizeKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto normal = normalize(normals.read4(i).xyz());
        write(output, i, dot(normal, lights.read4(i).xyz()));
    }

    Uniform<InputBuffer> normals;
    Uniform<InputBuffer> lights;
    Uniform<OutputBuffer> output;
    EACP_SHADER(normals, lights, output)
};

void benchDotNormalize()
{
    auto normals = randomFloats(streamCount, 0.1f, 2.f, 3);
    auto lights = randomFloats(streamCount, -1.f, 1.f, 4);
    auto kernel = DotNormalizeKernel {};

    benchOperation<float>(
        "Ops/DotNormalize",
        elements(vectorCount),
        kernel,
        [&](Bindings& bindings, Floats& output)
        {
            bindings.set(kernel.normals, normals);
            bindings.set(kernel.lights, lights);
            bindings.set(kernel.output, output);
        },
        dispatchOf(vectorCount),
        [&](Floats& output)
        {
            for (auto i = 0; i < vectorCount; ++i)
            {
                const auto* n = normals.data() + i * 4;
                const auto* l = lights.data() + i * 4;
                auto scale =
                    1.f / std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                output[i] =
                    n[0] * scale * l[0] + n[1] * scale * l[1] + n[2] * scale * l[2];
            }
        });
}

struct RoundingKernel final : ComputeKernel
{
    RoundingKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto x = a[i];
        auto y = b[i];
        write(output, i, min(floor(x), y) + max(round(y), x));
    }

    Uniform<InputBuffer> a;
    Uniform<InputBuffer> b;
    Uniform<OutputBuffer> output;
    EACP_SHADER(a, b, output)
};

void benchRounding()
{
    auto a = randomFloats(streamCount, -100.f, 100.f, 5);
    auto b = randomFloats(streamCount, -100.f, 100.f, 6);
    auto kernel = RoundingKernel {};

    benchOperation<float>(
        "Ops/FloorRoundMinMax",
        elements(streamCount),
        kernel,
        [&](Bindings& bindings, Floats& output)
        {
            bindings.set(kernel.a, a);
            bindings.set(kernel.b, b);
            bindings.set(kernel.output, output);
        },
        dispatchOf(streamCount),
        [&](Floats& output)
        {
            for (auto i = 0; i < streamCount; ++i)
                output[i] = std::fmin(std::floor(a[i]), b[i])
                            + std::fmax(std::round(b[i]), a[i]);
        });
}

struct RoundingChainKernel final : ComputeKernel
{
    RoundingChainKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto x = input[i];
        auto whole = floor(x) + ceil(x * 0.5f) + trunc(x * 0.25f);
        write(output, i, whole + round(x * 2.f) + fract(x));
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;
    EACP_SHADER(input, output)
};

void benchRoundingChain()
{
    auto input = randomFloats(streamCount, -100.f, 100.f, 21);
    auto kernel = RoundingChainKernel {};

    benchOperation<float>(
        "Ops/RoundingChain",
        elements(streamCount),
        kernel,
        [&](Bindings& bindings, Floats& output)
        {
            bindings.set(kernel.input, input);
            bindings.set(kernel.output, output);
        },
        dispatchOf(streamCount),
        [&](Floats& output)
        {
            for (auto i = 0; i < streamCount; ++i)
            {
                auto x = input[i];
                auto whole =
                    std::floor(x) + std::ceil(x * 0.5f) + std::trunc(x * 0.25f);
                auto fraction = std::fmin(x - std::floor(x), 0x1.fffffep-1f);
                output[i] = whole + std::round(x * 2.f) + fraction;
            }
        });
}

struct ArithmeticKernel final : ComputeKernel
{
    ArithmeticKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto x = a[i];
        auto y = b[i];
        auto sum = x * y + (x - y) * 0.5f;
        auto product = (sum + x) * (sum - y);
        write(output, i, (product - sum * x) / (product * product + 1.f));
    }

    Uniform<InputBuffer> a;
    Uniform<InputBuffer> b;
    Uniform<OutputBuffer> output;
    EACP_SHADER(a, b, output)
};

void benchArithmetic()
{
    auto a = randomFloats(streamCount, -2.f, 2.f, 22);
    auto b = randomFloats(streamCount, -2.f, 2.f, 23);
    auto kernel = ArithmeticKernel {};

    benchOperation<float>(
        "Ops/Arithmetic",
        elements(streamCount),
        kernel,
        [&](Bindings& bindings, Floats& output)
        {
            bindings.set(kernel.a, a);
            bindings.set(kernel.b, b);
            bindings.set(kernel.output, output);
        },
        dispatchOf(streamCount),
        [&](Floats& output)
        {
            for (auto i = 0; i < streamCount; ++i)
            {
                auto x = a[i];
                auto y = b[i];
                auto sum = x * y + (x - y) * 0.5f;
                auto product = (sum + x) * (sum - y);
                output[i] = (product - sum * x) / (product * product + 1.f);
            }
        });
}

struct CompareSelectKernel final : ComputeKernel
{
    CompareSelectKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto x = a[i];
        auto y = b[i];
        auto larger = select(x > y, x, y);
        auto bent = select(larger < 0.25f, larger * 0.5f, larger - 0.125f);
        auto limited = select(bent >= 0.75f, y, bent);
        write(output, i, select(limited != x, clamp(limited, -0.5f, 0.5f), x));
    }

    Uniform<InputBuffer> a;
    Uniform<InputBuffer> b;
    Uniform<OutputBuffer> output;
    EACP_SHADER(a, b, output)
};

void benchCompareSelect()
{
    auto a = randomFloats(streamCount, -1.f, 1.f, 24);
    auto b = randomFloats(streamCount, -1.f, 1.f, 25);
    auto kernel = CompareSelectKernel {};

    benchOperation<float>(
        "Ops/CompareSelect",
        elements(streamCount),
        kernel,
        [&](Bindings& bindings, Floats& output)
        {
            bindings.set(kernel.a, a);
            bindings.set(kernel.b, b);
            bindings.set(kernel.output, output);
        },
        dispatchOf(streamCount),
        [&](Floats& output)
        {
            for (auto i = 0; i < streamCount; ++i)
            {
                auto x = a[i];
                auto y = b[i];
                auto larger = x > y ? x : y;
                auto bent = larger < 0.25f ? larger * 0.5f : larger - 0.125f;
                auto limited = bent >= 0.75f ? y : bent;
                output[i] = limited != x ? std::clamp(limited, -0.5f, 0.5f) : x;
            }
        });
}

struct ConversionKernel final : ComputeKernel
{
    ConversionKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto x = input[i];
        write(output, i, x - toFloat(toInt(x)) + toFloat(toUInt(abs(x))));
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;
    EACP_SHADER(input, output)
};

void benchConversion()
{
    auto input = randomFloats(streamCount, -1000.f, 1000.f, 7);
    auto kernel = ConversionKernel {};

    benchOperation<float>(
        "Ops/FloatIntConversion",
        elements(streamCount),
        kernel,
        [&](Bindings& bindings, Floats& output)
        {
            bindings.set(kernel.input, input);
            bindings.set(kernel.output, output);
        },
        dispatchOf(streamCount),
        [&](Floats& output)
        {
            for (auto i = 0; i < streamCount; ++i)
            {
                auto x = input[i];
                output[i] = x - (float) (std::int32_t) x
                            + (float) (std::uint32_t) std::abs(x);
            }
        });
}

struct IntegerKernel final : ComputeKernel
{
    IntegerKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto mixed = input[i] * 2654435761u;
        auto folded = mixed ^ (mixed >> 15u);
        write(output, i, folded * 2246822519u + (folded << 7u));
    }

    Uniform<UIntInputBuffer> input;
    Uniform<UIntOutputBuffer> output;
    EACP_SHADER(input, output)
};

void benchInteger()
{
    auto input = randomWords(streamCount, 8);
    auto kernel = IntegerKernel {};

    benchOperation<std::uint32_t>(
        "Ops/IntMultiplyShift",
        elements(streamCount),
        kernel,
        [&](Bindings& bindings, UInts& output)
        {
            bindings.set(kernel.input, input);
            bindings.set(kernel.output, output);
        },
        dispatchOf(streamCount),
        [&](UInts& output)
        {
            for (auto i = 0; i < streamCount; ++i)
            {
                auto mixed = input[i] * 2654435761u;
                auto folded = mixed ^ (mixed >> 15u);
                output[i] = folded * 2246822519u + (folded << 7u);
            }
        });
}

struct ExpOperation
{
    static constexpr auto name = "Math/Exp";
    static constexpr auto low = -10.f;
    static constexpr auto high = 10.f;
    static Float shade(const Float& x) { return exp(x); }
    static float hand(float x) { return std::exp(x); }
};

struct Exp2Operation
{
    static constexpr auto name = "Math/Exp2";
    static constexpr auto low = -10.f;
    static constexpr auto high = 10.f;
    static Float shade(const Float& x) { return exp2(x); }
    static float hand(float x) { return std::exp2(x); }
};

struct LogOperation
{
    static constexpr auto name = "Math/Log";
    static constexpr auto low = 0.f;
    static constexpr auto high = 1000.f;
    static Float shade(const Float& x) { return log(x); }
    static float hand(float x) { return std::log(x); }
};

struct Log2Operation
{
    static constexpr auto name = "Math/Log2";
    static constexpr auto low = 0.f;
    static constexpr auto high = 1000.f;
    static Float shade(const Float& x) { return log2(x); }
    static float hand(float x) { return std::log2(x); }
};

struct TanhOperation
{
    static constexpr auto name = "Math/Tanh";
    static constexpr auto low = -4.f;
    static constexpr auto high = 4.f;
    static Float shade(const Float& x) { return tanh(x); }
    static float hand(float x) { return std::tanh(x); }
};

template <typename Operation>
struct TranscendentalKernel final : ComputeKernel
{
    TranscendentalKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, Operation::shade(input[i]));
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;
    EACP_SHADER(input, output)
};

template <typename Operation>
void benchTranscendental()
{
    auto input = randomFloats(streamCount, Operation::low, Operation::high, 9);
    auto kernel = TranscendentalKernel<Operation> {};

    benchOperation<float, TranscendentalMatch>(
        Operation::name,
        elements(streamCount),
        kernel,
        [&](Bindings& bindings, Floats& output)
        {
            bindings.set(kernel.input, input);
            bindings.set(kernel.output, output);
        },
        dispatchOf(streamCount),
        [&](Floats& output)
        {
            for (auto i = 0; i < streamCount; ++i)
                output[i] = Operation::hand(input[i]);
        });
}

struct PowKernel final : ComputeKernel
{
    PowKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, pow(bases[i], exponents[i]));
    }

    Uniform<InputBuffer> bases;
    Uniform<InputBuffer> exponents;
    Uniform<OutputBuffer> output;
    EACP_SHADER(bases, exponents, output)
};

void benchPow()
{
    auto bases = randomFloats(streamCount, 0.f, 10.f, 10);
    auto exponents = randomFloats(streamCount, -3.f, 3.f, 11);
    auto kernel = PowKernel {};

    benchOperation<float, TranscendentalMatch>(
        "Math/Pow",
        elements(streamCount),
        kernel,
        [&](Bindings& bindings, Floats& output)
        {
            bindings.set(kernel.bases, bases);
            bindings.set(kernel.exponents, exponents);
            bindings.set(kernel.output, output);
        },
        dispatchOf(streamCount),
        [&](Floats& output)
        {
            for (auto i = 0; i < streamCount; ++i)
                output[i] = std::pow(bases[i], exponents[i]);
        });
}

struct GatherKernel final : ComputeKernel
{
    GatherKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, input[indices[i]]);
    }

    Uniform<InputBuffer> input;
    Uniform<UIntInputBuffer> indices;
    Uniform<OutputBuffer> output;
    EACP_SHADER(input, indices, output)
};

void benchGather()
{
    auto input = randomFloats(streamCount, -1.f, 1.f, 12);
    auto indices = randomWords(streamCount, 13);

    for (auto& index: indices)
        index %= (std::uint32_t) streamCount;

    auto kernel = GatherKernel {};

    benchOperation<float>(
        "Memory/RandomGather",
        elements(streamCount),
        kernel,
        [&](Bindings& bindings, Floats& output)
        {
            bindings.set(kernel.input, input);
            bindings.set(kernel.indices, indices);
            bindings.set(kernel.output, output);
        },
        dispatchOf(streamCount),
        [&](Floats& output)
        {
            const auto* source = input.data();

            for (auto i = 0; i < streamCount; ++i)
                output[i] = source[indices[i]];
        });
}

constexpr auto halfScale = 1.5f;

struct HalfKernel final : ComputeKernel
{
    HalfKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, input[i] * halfScale);
    }

    Uniform<HalfInputBuffer> input;
    Uniform<HalfOutputBuffer> output;
    EACP_SHADER(input, output)
};

void benchHalf()
{
    auto input = Halves(streamCount);
    auto values = randomFloats(streamCount, -100.f, 100.f, 14);

    for (auto i = 0; i < streamCount; ++i)
        input[i] = halfFromFloat(values[i]);

    auto kernel = HalfKernel {};

    benchOperation<std::uint16_t>(
        "Memory/HalfReadWrite",
        elements(streamCount),
        kernel,
        [&](Bindings& bindings, Halves& output)
        {
            bindings.set(kernel.input, input);
            bindings.set(kernel.output, output);
        },
        dispatchOf(streamCount),
        [&](Halves& output)
        {
            for (auto i = 0; i < streamCount; ++i)
                output[i] = halfFromFloat(halfToFloat(input[i]) * halfScale);
        });
}

Halves randomHalves(int count, float low, float high, std::uint32_t seed)
{
    auto values = randomFloats(count, low, high, seed);
    auto halves = Halves(count);

    for (auto i = 0; i < count; ++i)
        halves[i] = halfFromFloat(values[i]);

    return halves;
}

struct HalfArithmeticKernel final : ComputeKernel
{
    HalfArithmeticKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto x = a[i];
        auto y = b[i];
        auto sum = x * y + x;
        auto difference = sum * 0.5f - y;
        write(output, i, difference * difference + sum);
    }

    Uniform<HalfInputBuffer> a;
    Uniform<HalfInputBuffer> b;
    Uniform<HalfOutputBuffer> output;
    EACP_SHADER(a, b, output)
};

float roundedToHalf(float value)
{
    return halfToFloat(halfFromFloat(value));
}

void benchHalfArithmetic()
{
    auto a = randomHalves(streamCount, -2.f, 2.f, 26);
    auto b = randomHalves(streamCount, -2.f, 2.f, 27);
    auto kernel = HalfArithmeticKernel {};

    benchOperation<std::uint16_t>(
        "Memory/HalfArithmetic",
        elements(streamCount),
        kernel,
        [&](Bindings& bindings, Halves& output)
        {
            bindings.set(kernel.a, a);
            bindings.set(kernel.b, b);
            bindings.set(kernel.output, output);
        },
        dispatchOf(streamCount),
        [&](Halves& output)
        {
            for (auto i = 0; i < streamCount; ++i)
            {
                auto x = halfToFloat(a[i]);
                auto y = halfToFloat(b[i]);
                auto sum = roundedToHalf(roundedToHalf(x * y) + x);
                auto difference = roundedToHalf(roundedToHalf(sum * 0.5f) - y);
                auto square = roundedToHalf(difference * difference);
                output[i] = halfFromFloat(square + sum);
            }
        });
}

struct PackedHalfKernel final : ComputeKernel
{
    PackedHalfKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        writeHalf2(output, i, input.readHalf2(i) * input.readHalf(i));
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;
    EACP_SHADER(input, output)
};

void benchPackedHalf()
{
    auto halves = randomHalves(2 * streamCount, -2.f, 2.f, 28);
    auto input = Floats(streamCount);

    for (auto i = 0; i < streamCount; ++i)
        input[i] = std::bit_cast<float>(
            halves[2 * i] | ((std::uint32_t) halves[2 * i + 1] << 16u));

    auto kernel = PackedHalfKernel {};

    benchOperation<float>(
        "Memory/PackedHalf",
        elements(streamCount),
        kernel,
        [&](Bindings& bindings, Floats& output)
        {
            bindings.set(kernel.input, input);
            bindings.set(kernel.output, output);
        },
        dispatchOf(streamCount),
        [&](Floats& output)
        {
            for (auto i = 0; i < streamCount; ++i)
            {
                auto scale = halfToFloat(halves[i]);
                auto low = halfFromFloat(halfToFloat(halves[2 * i]) * scale);
                auto high = halfFromFloat(halfToFloat(halves[2 * i + 1]) * scale);
                output[i] =
                    std::bit_cast<float>(low | ((std::uint32_t) high << 16u));
            }
        });
}

struct MaskedAssignKernel final : ComputeKernel
{
    MaskedAssignKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto x = input[i];
        auto value = var(x);
        ifThen(x > 0.f, [&] { value = x * 0.5f + 1.f; });
        write(output, i, value.get());
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;
    EACP_SHADER(input, output)
};

void benchMaskedAssign()
{
    auto input = randomFloats(streamCount, -1.f, 1.f, 15);
    auto kernel = MaskedAssignKernel {};

    benchOperation<float>(
        "Flow/MaskedAssign",
        elements(streamCount),
        kernel,
        [&](Bindings& bindings, Floats& output)
        {
            bindings.set(kernel.input, input);
            bindings.set(kernel.output, output);
        },
        dispatchOf(streamCount),
        [&](Floats& output)
        {
            for (auto i = 0; i < streamCount; ++i)
            {
                auto value = input[i];

                if (value > 0.f)
                    value = value * 0.5f + 1.f;

                output[i] = value;
            }
        });
}

constexpr auto unevenLoopThreads = streamCount / 16;
constexpr auto shortTrips = 4u;
constexpr auto longTrips = 200u;
constexpr auto oneInTwenty = 20u;

Vector<NamedNative> generatedOnly()
{
#if EACP_GENERATED_KERNELS
    return {NamedNative {"generated"}};
#else
    return {};
#endif
}

void benchUnevenLoop()
{
    auto input = randomFloats(unevenLoopThreads, -1.f, 1.f, 16);
    auto trips = randomWords(unevenLoopThreads, 17);

    for (auto& count: trips)
        count = count % oneInTwenty == 0u ? longTrips : shortTrips;

    auto kernel = UnevenLoopKernel {};

    benchOperation<float>(
        "Flow/UnevenLoop",
        elements(unevenLoopThreads),
        kernel,
        [&](Bindings& bindings, Floats& output)
        {
            bindings.set(kernel.input, input);
            bindings.set(kernel.trips, trips);
            bindings.set(kernel.output, output);
        },
        dispatchOf(unevenLoopThreads),
        [&](Floats& output)
        {
            for (auto i = 0; i < unevenLoopThreads; ++i)
            {
                auto value = input[i];

                for (auto step = 0u; step < trips[i]; ++step)
                    value = value * 0.99f + 0.01f;

                output[i] = value;
            }
        },
        generatedOnly());
}

constexpr auto audioBlockLength = 512;

// `hand(output)` writes the first `count` elements. Small counts are dispatched
// many times a run, which the clock could not time alone.
// `prepare` runs before each dispatch, inside the timing.
template <typename Kernel, typename Bind, typename Hand, typename Prepare>
void benchTranscendentalStream(std::string_view name,
                               int count,
                               Kernel& kernel,
                               Bind&& bind,
                               Hand&& hand,
                               Prepare&& prepare)
{
    auto repeats = count == audioBlockLength ? 200 : 1;

    benchOperation<float, TranscendentalMatch>(
        Strings::format("{}/{}", name, count).c_str(),
        {count, (long long) count * repeats},
        kernel,
        bind,
        [&](Executor& executor, const Bindings& bindings)
        {
            for (auto k = 0; k < repeats; ++k)
            {
                prepare();
                executor.dispatch(bindings, count);
            }
        },
        [&](Floats& output)
        {
            for (auto k = 0; k < repeats; ++k)
                hand(output);
        },
        generatedOnly());
}

void benchOscillator(int count)
{
    auto phases = randomFloats(count, 0.1f, 3.f, 21);
    auto kernel = OscillatorKernel {};
    kernel.gain = 0.8f;

    benchTranscendentalStream(
        "Stream/Oscillator",
        count,
        kernel,
        [&](Bindings& bindings, Floats& output)
        {
            bindings.set(kernel.phases, phases);
            bindings.set(kernel.output, output);
        },
        [&](Floats& output)
        {
            for (auto i = 0; i < count; ++i)
                output[i] = std::sin(phases[i]) * 0.8f;
        },
        noPreparation);
}

void benchSubharmonics(int count)
{
    auto phases = randomFloats(count, 0.1f, 3.f, 23);
    auto kernel = SubharmonicsKernel {};
    kernel.gain = 0.25f;

    benchTranscendentalStream(
        "Stream/Subharmonics",
        count,
        kernel,
        [&](Bindings& bindings, Floats& output)
        {
            bindings.set(kernel.phases, phases);
            bindings.set(kernel.output, output);
        },
        [&](Floats& output)
        {
            for (auto i = 0; i < count; ++i)
            {
                auto phase = phases[i];
                auto total = 0.f;

                for (auto octave = 0; octave < 4; ++octave)
                {
                    total += std::sin(phase);
                    phase *= 0.5f;
                }

                output[i] = total * 0.25f;
            }
        },
        noPreparation);
}

float saturatedByHand(float dry)
{
    auto curved = dry + dry * dry * dry * 0.25f;
    auto wet = std::tanh(curved * 2.5f);
    auto limited = wet / (std::abs(wet) * 0.1f + 1.f);
    return (dry + (limited - dry) * 0.7f) * 0.8f;
}

void benchSaturator(int count)
{
    auto input = randomFloats(count, -1.f, 1.f, 22);
    auto kernel = SaturatorKernel {};
    kernel.drive = 2.5f;
    kernel.wetness = 0.7f;
    kernel.gain = 0.8f;

    benchTranscendentalStream(
        "Stream/Saturator",
        count,
        kernel,
        [&](Bindings& bindings, Floats& output)
        {
            bindings.set(kernel.input, input);
            bindings.set(kernel.output, output);
        },
        [&](Floats& output)
        {
            for (auto i = 0; i < count; ++i)
                output[i] = saturatedByHand(input[i]);
        },
        noPreparation);
}

void benchInPlaceSaturator(int count)
{
    auto input = randomFloats(count, -1.f, 1.f, 22);
    auto kernel = InPlaceSaturatorKernel {};
    kernel.drive = 2.5f;
    kernel.wetness = 0.7f;
    kernel.gain = 0.8f;

    Floats* bound = nullptr;
    auto refill = [&](Floats& samples)
    { std::copy(input.begin(), input.end(), samples.begin()); };

    benchTranscendentalStream(
        "Stream/InPlaceSaturator",
        count,
        kernel,
        [&](Bindings& bindings, Floats& samples)
        {
            bindings.set(kernel.samples, samples);
            bound = &samples;
        },
        [&](Floats& samples)
        {
            refill(samples);

            for (auto& sample: samples)
                sample = saturatedByHand(sample);
        },
        [&] { refill(*bound); });
}

void benchStagedSaturator(int count)
{
    constexpr auto stageCount = 8u;

    auto input = randomFloats(count, -1.f, 1.f, 24);
    auto kernel = StagedSaturatorKernel {};
    kernel.drive = 1.5f;
    kernel.stages = stageCount;

    benchTranscendentalStream(
        "Stream/StagedSaturator",
        count,
        kernel,
        [&](Bindings& bindings, Floats& output)
        {
            bindings.set(kernel.input, input);
            bindings.set(kernel.output, output);
        },
        [&](Floats& output)
        {
            for (auto i = 0; i < count; ++i)
            {
                auto shaped = input[i];

                for (auto stage = 0u; stage < stageCount; ++stage)
                    shaped = std::tanh(input[i] * 1.5f + std::sin(shaped) * 0.5f);

                output[i] = shaped;
            }
        },
        noPreparation);
}

void benchTranscendentalStreams()
{
    for (auto count: {audioBlockLength, streamCount})
    {
        benchOscillator(count);
        benchSaturator(count);
        benchInPlaceSaturator(count);
        benchSubharmonics(count);
        benchStagedSaturator(count);
    }
}

struct GroupSumKernel final : ComputeKernel
{
    GroupSumKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, groupSum(input[i]));
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;
    EACP_SHADER(input, output)
};

// Whole numbers small enough that their sum is exact in any order.
Floats wholeNumbers(int count)
{
    auto values = Floats(count);

    for (auto i = 0; i < count; ++i)
        values[i] = (float) (i % 251 - 125);

    return values;
}

void benchGroupSum()
{
    constexpr auto width = ComputePass::threadGroupWidth;
    auto input = wholeNumbers(streamCount);
    auto kernel = GroupSumKernel {};

    benchOperation<float>(
        "Group/GroupSum",
        elements(streamCount),
        kernel,
        [&](Bindings& bindings, Floats& output)
        {
            bindings.set(kernel.input, input);
            bindings.set(kernel.output, output);
        },
        dispatchOf(streamCount),
        [&](Floats& output)
        {
            for (auto first = 0; first < streamCount; first += width)
            {
                auto sum = 0.f;

                for (auto lane = 0; lane < width; ++lane)
                    sum += input[first + lane];

                for (auto lane = 0; lane < width; ++lane)
                    output[first + lane] = sum;
            }
        });
}

constexpr auto matrixSide = simdMatrixSize;
constexpr auto matrixElements = matrixSide * matrixSide;
constexpr auto matrixProducts = vectorCount / matrixElements;

struct SimdMatrixKernel final : ComputeKernel
{
    SimdMatrixKernel()
        : ComputeKernel({simdGroupWidth})
    {
        compile();
    }

    void define() override
    {
        auto block = groupId() * (unsigned) matrixElements;
        auto stride = unsignedInteger((unsigned) matrixSide);
        auto product = simdMatrix();
        multiplyAccumulate(
            product, simdMatrix(a, block, stride), simdMatrix(b, block, stride));
        write(output, block, stride, product);
    }

    Uniform<InputBuffer> a;
    Uniform<InputBuffer> b;
    Uniform<OutputBuffer> output;
    EACP_SHADER(a, b, output)
};

void handMatrixProduct(const float* a, const float* b, float* output)
{
    for (auto row = 0; row < matrixSide; ++row)
    {
        auto sums = std::array<float, matrixSide> {};

        for (auto k = 0; k < matrixSide; ++k)
            for (auto column = 0; column < matrixSide; ++column)
                sums[(std::size_t) column] +=
                    a[row * matrixSide + k] * b[k * matrixSide + column];

        std::copy(sums.begin(), sums.end(), output + row * matrixSide);
    }
}

void benchSimdMatrix()
{
    auto a = randomFloats(vectorCount, -1.f, 1.f, 18);
    auto b = randomFloats(vectorCount, -1.f, 1.f, 19);
    auto kernel = SimdMatrixKernel {};

    benchOperation<float>(
        "Group/SimdMatrix8x8Multiply",
        elements(vectorCount),
        kernel,
        [&](Bindings& bindings, Floats& output)
        {
            bindings.set(kernel.a, a);
            bindings.set(kernel.b, b);
            bindings.set(kernel.output, output);
        },
        dispatchOf(matrixProducts * simdGroupWidth),
        [&](Floats& output)
        {
            for (auto product = 0; product < matrixProducts; ++product)
            {
                auto first = product * matrixElements;
                handMatrixProduct(
                    a.data() + first, b.data() + first, output.data() + first);
            }
        });
}

struct GainKernel final : ComputeKernel
{
    GainKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, input[i] * gain);
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;
    Uniform<Float> gain;
    EACP_SHADER(input, output, gain)
};

// One item is one whole dispatch, so its ns columns are ns per dispatch.
void benchSmallDispatch()
{
    constexpr auto lanes = 64;
    constexpr auto dispatches = 1000;

    auto input = randomFloats(lanes, -1.f, 1.f, 20);
    auto kernel = GainKernel {};

    benchOperation<float>(
        "Dispatch/64Lanes",
        {lanes, dispatches},
        kernel,
        [&](Bindings& bindings, Floats& output)
        {
            bindings.set(kernel.input, input);
            bindings.set(kernel.output, output);
        },
        [&](Executor& executor, const Bindings& bindings)
        {
            for (auto k = 0; k < dispatches; ++k)
            {
                kernel.gain = (float) k;
                executor.dispatch(bindings, lanes);
            }
        },
        [&](Floats& output)
        {
            for (auto k = 0; k < dispatches; ++k)
                for (auto i = 0; i < lanes; ++i)
                    output[i] = input[i] * (float) k;
        });
}

void benchOperations()
{
    Console::print(
        "\noperation kernels, one feature each (compare interp ms between "
        "builds: the hand-written\nloops are compiled for the baseline "
        "instruction set, so the ratio is not a target):");
    printHeader("kernel", "items");

    benchMatrixVector();
    benchDotNormalize();
    benchRounding();
    benchRoundingChain();
    benchArithmetic();
    benchCompareSelect();
    benchConversion();
    benchInteger();
    benchTranscendental<ExpOperation>();
    benchTranscendental<Exp2Operation>();
    benchTranscendental<LogOperation>();
    benchTranscendental<Log2Operation>();
    benchTranscendental<TanhOperation>();
    benchPow();
    benchGather();
    benchHalf();
    benchHalfArithmetic();
    benchPackedHalf();
    benchMaskedAssign();
    benchUnevenLoop();
    benchTranscendentalStreams();
    benchGroupSum();
    benchSimdMatrix();
    benchSmallDispatch();
}

#if EACP_BENCH_PATHS
// ------------------------------------------------------------------ BinKernel

using Graphics::Point;
using Graphics::Rect;

// Apps/GPU/PathBench's paths, unchanged.
Point onCircle(Point centre, float radius, float angle)
{
    return {centre.x + std::sin(angle) * radius,
            centre.y - std::cos(angle) * radius};
}

GPUWidgets::Path knobIndicator(float size, float value)
{
    constexpr auto startAngle = -2.356194f;
    constexpr auto sweepAngle = 4.712389f;

    auto centre = Point {size * 0.5f, size * 0.5f};
    auto outer = size * 0.5f - 1.f;
    auto thickness = std::max(2.f, size * 0.12f);
    auto inner = outer - thickness;
    auto sweep = sweepAngle * value;
    auto steps = std::max(8, (int) std::ceil(sweep * outer * 0.5f));

    auto path = GPUWidgets::Path {};
    path.moveTo(onCircle(centre, outer, startAngle));

    for (auto i = 1; i <= steps; ++i)
        path.lineTo(
            onCircle(centre, outer, startAngle + sweep * (float) i / (float) steps));

    for (auto i = steps; i >= 0; --i)
        path.lineTo(
            onCircle(centre, inner, startAngle + sweep * (float) i / (float) steps));

    path.close();

    auto pointerWidth = std::max(1.5f, size * 0.045f);
    auto angle = startAngle + sweep;
    auto tip = onCircle(centre, outer - thickness * 0.5f, angle);
    auto across =
        Point {std::cos(angle) * pointerWidth, std::sin(angle) * pointerWidth};

    path.moveTo({centre.x - across.x, centre.y - across.y});
    path.lineTo({tip.x - across.x, tip.y - across.y});
    path.lineTo({tip.x + across.x, tip.y + across.y});
    path.lineTo({centre.x + across.x, centre.y + across.y});
    path.close();

    return path;
}

GPUWidgets::Path qualityPanel(const Rect& panel)
{
    auto rounded =
        Rect {panel.w * 0.08f, panel.h * 0.05f, panel.w * 0.84f, panel.h * 0.30f};
    auto size = std::min(panel.w * 0.72f, panel.h * 0.48f);
    auto ellipse = Rect {(panel.w - size) * 0.5f, panel.h * 0.44f, size, size};

    auto path = GPUWidgets::Path {};
    path.addRoundedRect(rounded, rounded.h * 0.34f);
    path.addEllipse(ellipse);
    return path;
}

GPUWidgets::Path automationCurve(float width, float height, int lobes)
{
    auto path = GPUWidgets::Path {};
    path.moveTo({0.f, height * 0.5f});

    auto span = width / (float) lobes;

    for (auto i = 0; i < lobes; ++i)
    {
        auto x = span * (float) i;
        auto rising = (i % 2) == 0;
        auto to = rising ? height * 0.08f : height * 0.92f;
        auto from = rising ? height * 0.92f : height * 0.08f;

        path.cubicTo(x + span * 0.35f, from, x + span * 0.65f, to, x + span, to);
    }

    path.lineTo({width, height});
    path.lineTo({0.f, height});
    path.close();

    return path;
}

GPUWidgets::Path denseArtwork(float extent, int rings, int sides)
{
    auto path = GPUWidgets::Path {};
    auto centre = Point {extent * 0.5f, extent * 0.5f};

    for (auto ring = 0; ring < rings; ++ring)
    {
        auto radius = extent * 0.48f * (float) (ring + 1) / (float) rings;

        path.moveTo(onCircle(centre, radius, 0.f));

        for (auto i = 1; i < sides; ++i)
        {
            constexpr auto tau = 6.2831853f;
            auto angle = tau * (float) i / (float) sides;
            auto wobble = 1.f + 0.06f * std::sin(angle * 7.f + (float) ring);
            path.lineTo(onCircle(centre, radius * wobble, angle));
        }

        path.close();
    }

    return path;
}

GPUWidgets::Path fullWindowEllipse(float width, float height)
{
    auto path = GPUWidgets::Path {};
    path.addEllipse({0.f, 0.f, width, height});
    return path;
}

struct Case
{
    const char* name;
    GPUWidgets::Path path;
};

Vector<Case> pathBenchCases()
{
    auto cases = Vector<Case> {};
    cases.add({"knob indicator, 40pt", knobIndicator(40.f, 0.72f)});
    cases.add({"knob indicator, 96pt", knobIndicator(96.f, 0.72f)});
    cases.add({"PathQuality panel", qualityPanel({0.f, 0.f, 304.f, 497.f})});
    cases.add({"automation curve, 1200pt", automationCurve(1200.f, 192.f, 40)});
    cases.add({"full-window ellipse", fullWindowEllipse(1600.f, 1000.f)});
    cases.add({"artwork, 4k segments", denseArtwork(900.f, 40, 100)});
    cases.add({"artwork, 20k segments", denseArtwork(900.f, 100, 200)});
    cases.add({"artwork, 100k segments", denseArtwork(900.f, 200, 500)});
    return cases;
}

constexpr auto pathScale = 2.f;
constexpr auto tileSize = GPUWidgets::PathIndexedKernel::tileSize;
constexpr auto tileEdge = (float) tileSize;
constexpr auto countMode = GPUWidgets::BinKernel::countMode;
constexpr auto fillMode = GPUWidgets::BinKernel::fillMode;

// CoverageBatch::add, gathered by hand as PathKernelCpuTests does, so both
// sides get the batch's arrays rather than its private buffers.
struct Scene
{
    Floats segments;
    Floats records;
    Floats segmentStarts;

    int paths = 0;
    int cells = 0;
    int tiles = 0;
    int entries = 0;

    int segmentCount() const { return segments.size() / 4; }
    int tileSlots() const { return tiles + 1; }
};

void gatherInto(Scene& scene, const GPUWidgets::Path& path)
{
    auto rasterizer = GPUWidgets::PathRasterizer {};
    rasterizer.setScale(pathScale);
    rasterizer.setPath(path);

    if (rasterizer.isEmpty())
        return;

    scene.segmentStarts.add((float) scene.segmentCount());

    scene.records.add((float) scene.cells);
    scene.records.add((float) rasterizer.getCoverageWidth());
    scene.records.add((float) rasterizer.getCoverageHeight());
    scene.records.add((float) scene.tiles);

    for (auto i = 0; i < 4; ++i)
        scene.records.add(0.f);

    for (auto value: rasterizer.getSegments())
        scene.segments.add(value);

    scene.cells += rasterizer.getCellCount();
    scene.tiles += rasterizer.getTileCount();
    scene.entries += rasterizer.getEntryBound();
    ++scene.paths;
}

void finish(Scene& scene)
{
    scene.segmentStarts.add((float) scene.segmentCount());
}

// The arrays one side bins into. The offsets are the prefix sum of what the
// count left, and the counts are zeroed behind it, exactly as PrefixSum leaves
// them for the fill.
struct BinArrays
{
    explicit BinArrays(const Scene& scene)
        : cells(UInts(scene.cells))
        , counts(UInts(scene.tileSlots()))
        , offsets(UInts(scene.tileSlots()))
        , entries(Floats(4 * std::max(1, scene.entries)))
    {
    }

    void clearForCount()
    {
        std::fill(cells.begin(), cells.end(), 0u);
        std::fill(counts.begin(), counts.end(), 0u);
    }

    void sumForFill()
    {
        auto running = std::uint32_t {0};

        for (auto i = 0; i < counts.size(); ++i)
        {
            offsets[i] = running;
            running += counts[i];
        }
    }

    void clearForFill() { std::fill(counts.begin(), counts.end(), 0u); }

    UInts cells;
    UInts counts;
    UInts offsets;
    Floats entries;
};

int tileOf(float coordinate)
{
    return (int) std::floor(coordinate * (1.f / tileEdge));
}

int tileAfter(float coordinate)
{
    return (int) std::ceil(coordinate * (1.f / tileEdge));
}

std::uint32_t tilesWideOf(std::uint32_t width)
{
    return (width + (unsigned) (tileSize - 1)) / (unsigned) tileSize;
}

void handCrossing(BinArrays& arrays,
                  std::uint32_t cellBase,
                  std::uint32_t height,
                  std::uint32_t tilesWide,
                  std::uint32_t column,
                  float top,
                  float bottom,
                  float winding)
{
    if (column >= tilesWide)
        return;

    auto columnBase = cellBase + column * height;
    auto last = std::min((int) std::ceil(bottom), (int) height);

    for (auto row = std::max((int) std::floor(top), 0); row < last; ++row)
    {
        auto rowTop = std::max(top, (float) row);
        auto rowBottom = std::min(bottom, (float) (row + 1));
        auto covered = rowBottom - rowTop;

        if (covered > 0.f)
        {
            auto scaled = covered * winding + 0.5f;
            arrays.cells[(int) (columnBase + (std::uint32_t) row)] +=
                (std::uint32_t) (int) std::floor(scaled);
        }
    }
}

// BinKernel, written as the loop over paths and their segments a person would
// write on the CPU: the same clip, the same crossings, the same filing.
void handBin(const Scene& scene, BinArrays& arrays, unsigned mode)
{
    auto capacity = (std::uint32_t) scene.entries;

    for (auto path = 0; path < scene.paths; ++path)
    {
        const auto* record = scene.records.data() + path * 8;
        auto cellBase = (std::uint32_t) record[0];
        auto height = (std::uint32_t) record[2];
        auto tilesWide = tilesWideOf((std::uint32_t) record[1]);
        auto tilesHigh = tilesWideOf(height);
        auto tileBase = (std::uint32_t) record[3];

        auto first = (int) scene.segmentStarts[path];
        auto end = (int) scene.segmentStarts[path + 1];

        for (auto item = first; item < end; ++item)
        {
            const auto* segment = scene.segments.data() + item * 4;
            auto fromX = segment[0];
            auto fromY = segment[1];
            auto topY = std::min(segment[1], segment[3]);
            auto bottomY = std::max(segment[1], segment[3]);
            auto slope = (segment[2] - segment[0]) / (segment[3] - segment[1]);
            auto winding = segment[3] > segment[1] ? GPUWidgets::backdropFixedScale
                                                   : -GPUWidgets::backdropFixedScale;

            auto lastRow = std::min(tileAfter(bottomY) - 1, (int) tilesHigh - 1);

            for (auto row = std::max(tileOf(topY), 0); row <= lastRow; ++row)
            {
                auto bandTop = std::max(topY, (float) row * tileEdge);
                auto bandBottom = std::min(bottomY, (float) (row + 1) * tileEdge);

                if (!(bandBottom > bandTop))
                    continue;

                auto enters = fromX + (bandTop - fromY) * slope;
                auto leaves = fromX + (bandBottom - fromY) * slope;
                auto beyond = std::max(tileAfter(std::max(enters, leaves)), 0);

                if (mode == countMode)
                    handCrossing(arrays,
                                 cellBase,
                                 height,
                                 tilesWide,
                                 (std::uint32_t) beyond,
                                 bandTop,
                                 bandBottom,
                                 winding);

                auto lastColumn = std::min(beyond - 1, (int) tilesWide - 1);

                for (auto column = std::max(tileOf(std::min(enters, leaves)), 0);
                     column <= lastColumn;
                     ++column)
                {
                    auto tile = tileBase + (std::uint32_t) row * tilesWide
                                + (std::uint32_t) column;

                    if (mode == countMode)
                    {
                        ++arrays.counts[(int) tile];
                        continue;
                    }

                    auto at =
                        arrays.offsets[(int) tile] + arrays.counts[(int) tile]++;

                    if (at < capacity)
                        std::memcpy(arrays.entries.data() + 4 * at,
                                    segment,
                                    4 * sizeof(float));
                }
            }
        }
    }
}

// Where the fill puts a segment inside its own tile's run is whatever the
// tile's cursor handed out, and the interpreter hands them out a group of lanes
// at a time rather than a segment at a time. So each tile's run is compared as
// a set, each entry in it bit for bit.
bool sameRuns(const char* name, const BinArrays& interpreted, const BinArrays& hand)
{
    using Entry = std::array<std::uint32_t, 4>;

    auto runOf = [](const BinArrays& arrays, int tile)
    {
        auto run = Vector<Entry> {};
        auto begin = (int) arrays.offsets[tile];

        for (auto i = 0; i < (int) arrays.counts[tile]; ++i)
        {
            auto entry = Entry {};
            std::memcpy(entry.data(),
                        arrays.entries.data() + 4 * (begin + i),
                        sizeof(Entry));
            run.add(entry);
        }

        std::sort(run.begin(), run.end());
        return run;
    };

    for (auto tile = 0; tile + 1 < interpreted.counts.size(); ++tile)
    {
        if (!(runOf(interpreted, tile) == runOf(hand, tile)))
        {
            Console::print(Strings::format(
                "  !! {}: tile {} holds different segments", name, tile));
            return false;
        }
    }

    return true;
}

void benchScene(const char* name, const Scene& scene)
{
    if (!isSelected(name))
        return;

    auto kernel = GPUWidgets::BinKernel {};
    kernel.entryCapacity = (std::uint32_t) scene.entries;
    kernel.pathCount = scene.paths;

    auto executor = InterpretedExecutor {kernel};

    if (!executor.isValid())
    {
        Console::print(
            Strings::format("  {:<34} invalid plan: {}", name, executor.reason()));
        ++gMismatches;
        return;
    }

    auto interpreted = BinArrays {scene};
    auto hand = BinArrays {scene};

    auto bindings = Bindings {};
    bindings.set(kernel.segments, scene.segments);
    bindings.set(kernel.records, scene.records);
    bindings.set(kernel.pathStarts, scene.segmentStarts);
    bindings.set(kernel.cells, interpreted.cells);
    bindings.set(kernel.tileCounts, interpreted.counts);
    bindings.set(kernel.tileOffsets, interpreted.offsets);
    bindings.set(kernel.tileSegments, interpreted.entries);

    auto segments = scene.segmentCount();
    auto footprint = executor.plan().footprintBytes();

    kernel.mode = countMode;

    auto countInterpreted = timeRuns([&] { interpreted.clearForCount(); },
                                     [&] { executor.dispatch(bindings, segments); });
    auto countHand = timeRuns([&] { hand.clearForCount(); },
                              [&] { handBin(scene, hand, countMode); });

    auto counted = sameWords(name, interpreted.cells, hand.cells)
                   && sameWords(name, interpreted.counts, hand.counts);

    auto label = std::string(name) + " / count";
    printRow(
        label.c_str(), segments, countInterpreted, countHand, footprint, counted);

    auto nativeExecutor = Executor {kernel};
    nativeExecutor.setNativeKernel(nativeBinCount);

    auto native = BinArrays {scene};
    auto nativeBindings = bindings;
    nativeBindings.set(kernel.cells, native.cells);
    nativeBindings.set(kernel.tileCounts, native.counts);
    nativeBindings.set(kernel.tileOffsets, native.offsets);
    nativeBindings.set(kernel.tileSegments, native.entries);

    auto countNative =
        timeRuns([&] { native.clearForCount(); },
                 [&] { nativeExecutor.dispatch(nativeBindings, segments); });

    auto nativeCounted = sameWords(name, native.cells, interpreted.cells)
                         && sameWords(name, native.counts, interpreted.counts);

    label = std::string(name) + " / native count";
    printRow(
        label.c_str(), segments, countNative, countHand, footprint, nativeCounted);

#if EACP_GENERATED_KERNELS
    auto generatedExecutor = Executor {kernel};
    useNative(generatedExecutor, nullptr, "generated binning");

    auto countGenerated =
        timeRuns([&] { native.clearForCount(); },
                 [&] { generatedExecutor.dispatch(nativeBindings, segments); });

    auto generatedCounted = sameWords(name, native.cells, interpreted.cells)
                            && sameWords(name, native.counts, interpreted.counts);

    label = std::string(name) + " / generated count";
    printRow(label.c_str(),
             segments,
             countGenerated,
             countHand,
             footprint,
             generatedCounted);
#endif

    interpreted.sumForFill();
    native.sumForFill();
    hand.sumForFill();

    kernel.mode = fillMode;

    auto fillInterpreted = timeRuns([&] { interpreted.clearForFill(); },
                                    [&] { executor.dispatch(bindings, segments); });
    auto fillHand = timeRuns([&] { hand.clearForFill(); },
                             [&] { handBin(scene, hand, fillMode); });

    auto filled = sameWords(name, interpreted.counts, hand.counts)
                  && sameRuns(name, interpreted, hand);

    label = std::string(name) + " / fill";
    printRow(label.c_str(), segments, fillInterpreted, fillHand, footprint, filled);

#if EACP_GENERATED_KERNELS
    auto fillGenerated =
        timeRuns([&] { native.clearForFill(); },
                 [&] { generatedExecutor.dispatch(nativeBindings, segments); });

    auto generatedFilled = sameWords(name, native.counts, interpreted.counts)
                           && sameRuns(name, interpreted, native);

    label = std::string(name) + " / generated fill";
    printRow(label.c_str(),
             segments,
             fillGenerated,
             fillHand,
             footprint,
             generatedFilled);
#endif

    gSink += interpreted.counts.back() + hand.counts.back();
}

void benchBinning()
{
    Console::print(
        Strings::format("\nBinKernel over the PathBench scene (scale {:.0f}), per "
                        "segment:",
                        (double) pathScale));
    printHeader("path / pass", "segments");

    auto cases = pathBenchCases();
    auto whole = Scene {};

    for (const auto& item: cases)
    {
        auto scene = Scene {};
        gatherInto(scene, item.path);
        finish(scene);
        benchScene(item.name, scene);

        gatherInto(whole, item.path);
    }

    finish(whole);
    benchScene("all eight as one batch", whole);
}
#endif
} // namespace

// The stream kernels again at each batch width, one group per batch first,
// with no byte budget to narrow the widest.
void sweepBatchWidths()
{
    for (auto lanes: {64, 256, 512, 1024, 2048, 4096})
    {
        Console::print("");
        benchStreams(PlanOptions {lanes, std::numeric_limits<std::size_t>::max()});
    }
}

int main(int argc, char** argv)
{
    auto sweep = false;

    auto cli = Args::Parser {"CpuComputeBench",
                             "eacp-cpu-compute's interpreter against hand-written "
                             "C++. Exits 1 if any result differs."};
    cli.flag("--sweep", sweep, "time the stream kernels again at each batch width");
    cli.option("--filter",
               gFilter,
               "run only the rows whose name contains this, case-sensitive");

    if (auto code = cli.exitCodeFor(cli.parse(argc, argv)))
        return *code;

#if !defined(NDEBUG)
    Console::print("Note: a Debug build -- the executor is always optimised, but "
                   "build Release for representative numbers.\n");
#endif

    Console::print("eacp-cpu-compute benchmark | interpreter vs hand-written C++, "
                   "median of runs\n");

    benchStreams(PlanOptions {});
    benchOperations();

    if (sweep)
        sweepBatchWidths();

#if EACP_BENCH_PATHS
    benchBinning();
#else
    Console::print("\nBinKernel skipped: this build has no eacp-gpuwidgets.");
#endif

    if (gRowsSelected == 0)
    {
        Console::print(Strings::format("\nno row's name contains '{}'", gFilter));
        return 1;
    }

    Console::print(
        Strings::format("\nchecksum {}", static_cast<std::uint64_t>(gSink)));

    if (gMismatches > 0)
    {
        Console::print(Strings::format(
            "\n{} MISMATCH{} between the interpreter and the hand-written loops",
            gMismatches,
            gMismatches == 1 ? "" : "ES"));
        return 1;
    }

    return 0;
}
