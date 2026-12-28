#include <eacp/Core/App/Args.h>
#include <eacp/Core/Platform/ScopedAutoReleasePool.h>
#include <eacp/Core/Threads/Thread.h>
#include <eacp/Core/Utils/Time.h>
#include <eacp/GPU/GPU.h>
#include <eacp/TestSupport/ThreadCpuTime.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

// The round trip from an input block in CPU memory to its output back in CPU
// memory, for a kernel that does next to nothing.

using namespace eacp;
using namespace eacp::GPU;

namespace
{
constexpr auto sampleRate = 48000.0;
constexpr auto blockSizes = Array<int, 4> {64, 128, 256, 512};

using Block = Vector<float>;

struct Settings
{
    int warmUps = 200;
    int runs = 2000;
    int deadlinePercent = 50;
    int busyThreads = 0;
    bool realtime = true;
};

enum class Pacing
{
    BackToBack,
    Paced
};

double periodMsFor(int frames)
{
    return frames / sampleRate * 1000.0;
}

std::chrono::nanoseconds nanoseconds(double milliseconds)
{
    return std::chrono::nanoseconds {(std::int64_t) (milliseconds * 1e6)};
}

Threads::ThreadOptions
    threadOptions(std::string_view name, int frames, const Settings& settings)
{
    auto options = Threads::ThreadOptions {std::string {name}};

    if (settings.realtime)
        options.realtime = Threads::RealtimeOptions::forAudio(frames, sampleRate);

    return options;
}

// Ordinary-priority threads that spin for as long as this lives.
class BusyThreads
{
public:
    explicit BusyThreads(int count)
    {
        for (auto i = 0; i < count; ++i)
            threads.add(Threads::Thread([this] { spin(); }, {"Busy Thread"}));
    }

    ~BusyThreads() { stopping.store(true, std::memory_order_relaxed); }

    BusyThreads(const BusyThreads&) = delete;
    BusyThreads& operator=(const BusyThreads&) = delete;

private:
    void spin() const
    {
        while (!stopping.load(std::memory_order_relaxed))
        {
        }
    }

    std::atomic<bool> stopping {false};
    Vector<Threads::Thread> threads;
};

struct ScaleKernel final : ComputeProgram
{
    ScaleKernel() { compile(); }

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

struct Processor
{
    Processor(Device& deviceToUse, int framesToUse)
        : device(deviceToUse)
        , frames(framesToUse)
        , bytes((std::int64_t) sizeof(float) * frames)
        , source(device.makeBuffer(bytes, BufferUsage::Storage))
        , destination(device.makeBuffer(bytes, BufferUsage::Storage))
    {
        kernel.input = source;
        kernel.output = destination;
        kernel.prepare(device);

        if (PreparedCompute::isSupported(device))
            prepared.emplace(device, kernel, frames);
    }

    bool processOrdinary(const Block& input, Block& output)
    {
        source.updateUnordered(input.data(), bytes);
        auto commands = device.makeCommandBuffer();

        {
            auto pass = commands.beginCompute();
            pass.dispatch(kernel, frames);
        }

        commands.submit();
        commands.wait();
        destination.read(output.data(), bytes);
        return true;
    }

    template <typename WaitForOutput>
    bool processPrepared(const Block& input,
                         Block& output,
                         WaitForOutput&& waitForOutput)
    {
        std::memcpy(prepared->inputBytes(kernel.input).data(),
                    input.data(),
                    (std::size_t) bytes);

        if (!prepared->submit())
            return false;

        waitForOutput(*prepared);

        std::memcpy(output.data(),
                    prepared->outputBytes(kernel.output).data(),
                    (std::size_t) bytes);
        return !prepared->failed();
    }

    Device& device;
    int frames;
    std::int64_t bytes;
    Buffer source;
    Buffer destination;
    ScaleKernel kernel;
    std::optional<PreparedCompute> prepared;
};

struct ScaleParameters
{
    float gain = 0.f;
};

using ScaleCompute = RealtimeCompute<ScaleKernel, ScaleParameters>;

enum class HandOffMode
{
    NextBlock,
    SameBlock
};

enum class WorkerWait
{
    Sleeping,
    Spinning
};

RealtimeComputeOptions handOffOptions(HandOffMode mode,
                                      WorkerWait workerWait,
                                      int frames,
                                      const Settings& settings)
{
    constexpr auto periodsCoveringLateCallers = 2.0;
    const auto periodMs = periodMsFor(frames);

    auto options = RealtimeComputeOptions {.count = frames};
    auto& handOff = options.handOff;
    handOff.inputBytes = (int) sizeof(float) * frames;
    handOff.outputBytes = handOff.inputBytes;
    handOff.thread = threadOptions("GPU Latency Worker", frames, settings);

    if (mode == HandOffMode::SameBlock)
    {
        handOff.latencyBlocks = 0;
        handOff.deadline = nanoseconds(periodMs * settings.deadlinePercent / 100.0);
    }

    if (workerWait == WorkerWait::Spinning)
        handOff.workerSpin = nanoseconds(periodMs * periodsCoveringLateCallers);

    return options;
}

// The hand-off worker's CPU time, as of the last block it took.
using WorkerCpuTime = std::atomic<std::chrono::nanoseconds>;

ScaleCompute::Setup scaleSetup(int frames, WorkerCpuTime& workerCpuTime)
{
    const auto bytes = (std::int64_t) sizeof(float) * frames;

    return {
        .makeBuffers =
            [bytes](RealtimeComputeBuffers& buffers, ScaleKernel& kernel)
        {
            kernel.input = buffers.make(bytes);
            kernel.output = buffers.make(bytes);
        },
        .setParameters =
            [&workerCpuTime](ScaleKernel& kernel, const ScaleParameters& parameters)
        {
            kernel.gain = parameters.gain;
            workerCpuTime =
                Testing::threadCpuTime().value_or(std::chrono::nanoseconds::zero());
        },
        .input = &ScaleKernel::input,
        .output = &ScaleKernel::output};
}

// Deadlines on a fixed grid, as an audio device's are: one missed is skipped.
class BlockClock
{
public:
    explicit BlockClock(double periodMs)
        : period((std::int64_t) (periodMs * 1e6))
        , deadline(Time::Instant::now().nanoseconds)
    {
    }

    void sleepUntilNextBlock()
    {
        const auto now = Time::Instant::now().nanoseconds;

        while (deadline <= now)
            deadline += period;

        std::this_thread::sleep_for(std::chrono::nanoseconds {deadline - now});
    }

private:
    std::int64_t period;
    std::int64_t deadline;
};

struct Result
{
    Time::Samples latencies;
    int late = 0;
    int mismatches = 0;
    std::optional<std::uint64_t> missed = std::nullopt;
    std::optional<double> workerCpuShare = std::nullopt;
};

float gainFor(int round)
{
    return (float) (round % 7 + 2);
}

void fillInput(Block& input, int round)
{
    for (auto i = 0; i < input.size(); ++i)
        input[i] = (float) (round + i);
}

bool isScaled(const Block& input, const Block& output, float gain)
{
    for (auto i = 0; i < input.size(); ++i)
        if (output[i] != input[i] * gain)
            return false;

    return true;
}

template <typename Process>
Result measure(Processor& processor,
               Pacing pacing,
               const Settings& settings,
               Process&& process)
{
    const auto periodMs = periodMsFor(processor.frames);
    auto input = Block(processor.frames);
    auto output = Block(processor.frames);
    auto result = Result {};
    auto clock = BlockClock {periodMs};

    for (auto round = 0; round < settings.warmUps + settings.runs; ++round)
    {
        auto pool = ScopedAutoReleasePool {};
        const auto gain = gainFor(round);
        fillInput(input, round);
        processor.kernel.gain = gain;

        if (pacing == Pacing::Paced)
            clock.sleepUntilNextBlock();

        const auto stopwatch = Time::Stopwatch {};
        const auto processed = process(input, output);
        const auto latencyMs = stopwatch.elapsedMilliseconds();

        if (!processed || !isScaled(input, output, gain))
            ++result.mismatches;

        if (round < settings.warmUps)
            continue;

        result.latencies.add(latencyMs);

        if (latencyMs > periodMs)
            ++result.late;
    }

    return result;
}

Result measureHandOff(ScaleCompute& compute,
                      const WorkerCpuTime& workerCpuTime,
                      int latencyBlocks,
                      int frames,
                      const Settings& settings)
{
    const auto periodMs = periodMsFor(frames);
    const auto bytes = (int) sizeof(float) * frames;
    auto input = Block(frames);
    auto dueInput = Block(frames);
    auto output = Block(frames);
    auto result = Result {};
    auto missedInWarmUp = compute.missedBlocks();
    auto warmUpCpuTime = workerCpuTime.load();
    auto sinceWarmUp = Time::Stopwatch {};
    auto clock = BlockClock {periodMs};

    const auto inputBytes =
        Span {reinterpret_cast<const std::uint8_t*>(input.data()), bytes};
    const auto outputBytes =
        Span {reinterpret_cast<std::uint8_t*>(output.data()), bytes};

    for (auto round = 0; round < settings.warmUps + settings.runs; ++round)
    {
        if (round == settings.warmUps)
        {
            missedInWarmUp = compute.missedBlocks();
            warmUpCpuTime = workerCpuTime.load();
            sinceWarmUp.restart();
        }

        const auto dueRound = round - latencyBlocks;
        const auto parameters = ScaleParameters {gainFor(round)};
        fillInput(input, round);
        fillInput(dueInput, dueRound);
        clock.sleepUntilNextBlock();

        const auto stopwatch = Time::Stopwatch {};
        const auto answer = compute.process(inputBytes, parameters, outputBytes);
        const auto latencyMs = stopwatch.elapsedMilliseconds();

        if (answer == Threads::HandOffResult::Fresh
            && !isScaled(dueInput, output, gainFor(dueRound)))
            ++result.mismatches;

        if (round < settings.warmUps)
            continue;

        result.latencies.add(latencyMs);

        if (latencyMs > periodMs)
            ++result.late;
    }

    result.missed = compute.missedBlocks() - missedInWarmUp;

    if (Testing::threadCpuTime())
    {
        using Milliseconds = std::chrono::duration<double, std::milli>;
        const auto cpuTime = Milliseconds {workerCpuTime.load() - warmUpCpuTime};
        result.workerCpuShare = cpuTime.count() / sinceWarmUp.elapsedMilliseconds();
    }

    return result;
}

void printHeader()
{
    Console::print(Strings::format("{:<14} {:<12} {:>6} {:>8} {:>8} {:>8} {:>8} "
                                   "{:>8} {:>8} {:>7} {:>4} {:>7} {:>7}",
                                   "path",
                                   "pacing",
                                   "frames",
                                   "period",
                                   "min",
                                   "median",
                                   "p99",
                                   "p99.9",
                                   "max",
                                   "late",
                                   "bad",
                                   "miss",
                                   "cpu"));
}

void printRow(std::string_view path, Pacing pacing, int frames, const Result& result)
{
    const auto isPaced = pacing == Pacing::Paced;
    const auto& latencies = result.latencies;
    const auto microseconds = [&](double fraction)
    { return latencies.percentile(fraction) * 1000.0; };

    const auto percentOfRuns = [&](auto count)
    {
        return Strings::format("{:.2f}%", 100.0 * (double) count / latencies.size());
    };

    const auto late = isPaced ? percentOfRuns(result.late) : std::string {"-"};
    const auto missed =
        result.missed ? percentOfRuns(*result.missed) : std::string {"-"};
    const auto workerCpu =
        result.workerCpuShare
            ? Strings::format("{:.1f}%", 100.0 * *result.workerCpuShare)
            : std::string {"-"};

    Console::print(Strings::format("{:<14} {:<12} {:>6} {:>8.0f} {:>8.1f} {:>8.1f} "
                                   "{:>8.1f} {:>8.1f} {:>8.1f} {:>7} {:>4} {:>7} "
                                   "{:>7}",
                                   path,
                                   isPaced ? "paced" : "back-to-back",
                                   frames,
                                   frames / sampleRate * 1e6,
                                   microseconds(0.0),
                                   microseconds(0.5),
                                   microseconds(0.99),
                                   microseconds(0.999),
                                   microseconds(1.0),
                                   late,
                                   result.mismatches,
                                   missed,
                                   workerCpu));
}

int benchPaths(Processor& processor, Pacing pacing, const Settings& settings)
{
    auto mismatches = 0;

    const auto run = [&](std::string_view path, auto&& process)
    {
        const auto result = measure(processor, pacing, settings, process);
        printRow(path, pacing, processor.frames, result);
        mismatches += result.mismatches;
    };

    run("ordinary",
        [&](const Block& input, Block& output)
        { return processor.processOrdinary(input, output); });

    if (!processor.prepared)
        return mismatches;

    const auto runPrepared = [&](std::string_view path, auto&& waitForOutput)
    {
        run(path,
            [&](const Block& input, Block& output)
            { return processor.processPrepared(input, output, waitForOutput); });
    };

    runPrepared("prepared wait", [](PreparedCompute& prepared) { prepared.wait(); });

    runPrepared("prepared spin",
                [](PreparedCompute& prepared)
                {
                    while (!prepared.isComplete())
                    {
                    }
                });

    return mismatches;
}

struct HandOffOutcome
{
    int workers = 0;
    int readyWorkers = 0;
    int preparedWorkers = 0;
    int realtimeWorkers = 0;
    std::uint64_t dropped = 0;
    int mismatches = 0;
};

void benchHandOff(std::string_view path,
                  HandOffMode mode,
                  WorkerWait workerWait,
                  int frames,
                  const Settings& settings,
                  HandOffOutcome& outcome)
{
    const auto options = handOffOptions(mode, workerWait, frames, settings);
    auto workerCpuTime = WorkerCpuTime {};
    auto compute = ScaleCompute {options, scaleSetup(frames, workerCpuTime)};
    ++outcome.workers;

    Time::waitUntil([&] { return compute.isReady() || compute.isRefused(); },
                    Time::MS {30000});

    if (!compute.isReady())
        return;

    ++outcome.readyWorkers;
    outcome.preparedWorkers += compute.isPrepared() ? 1 : 0;
    outcome.realtimeWorkers += compute.isWorkerRealtime() ? 1 : 0;

    const auto result = measureHandOff(
        compute, workerCpuTime, options.handOff.latencyBlocks, frames, settings);
    printRow(path, Pacing::Paced, frames, result);
    outcome.dropped += compute.droppedBlocks();
    outcome.mismatches += result.mismatches;
}

HandOffOutcome benchHandOffs(int frames, const Settings& settings)
{
    auto outcome = HandOffOutcome {};

    const auto run = [&](std::string_view path, HandOffMode mode, WorkerWait wait)
    { benchHandOff(path, mode, wait, frames, settings, outcome); };

    run("next, sleeping", HandOffMode::NextBlock, WorkerWait::Sleeping);
    run("next, spinning", HandOffMode::NextBlock, WorkerWait::Spinning);
    run("same, sleeping", HandOffMode::SameBlock, WorkerWait::Sleeping);
    run("same, spinning", HandOffMode::SameBlock, WorkerWait::Spinning);
    return outcome;
}

struct Outcome
{
    bool hasDevice = false;
    bool canPrepare = false;
    int mismatches = 0;
    HandOffOutcome handOffs;
};

Outcome benchBlockSize(int frames, const Settings& settings)
{
    auto device = Device();

    if (!device.isValid())
        return {};

    auto outcome = Outcome {true, PreparedCompute::isSupported(device)};
    auto processor = Processor {device, frames};

    for (auto pacing: {Pacing::BackToBack, Pacing::Paced})
        outcome.mismatches += benchPaths(processor, pacing, settings);

    outcome.handOffs = benchHandOffs(frames, settings);
    outcome.mismatches += outcome.handOffs.mismatches;
    return outcome;
}

struct ThreadOutcome : Outcome
{
    bool wasRealtime = false;
};

ThreadOutcome benchOnOwnThread(int frames, const Settings& settings)
{
    auto outcome = ThreadOutcome {};
    auto thread = Threads::Thread(
        [&] { static_cast<Outcome&>(outcome) = benchBlockSize(frames, settings); },
        threadOptions("GPU Latency Bench", frames, settings));

    const auto wasRealtime = thread.isRealtime();
    thread.join();
    outcome.wasRealtime = wasRealtime;
    return outcome;
}

void printHandOffThreads(const ThreadOutcome& outcome)
{
    const auto& handOffs = outcome.handOffs;

    Console::print(Strings::format(
        "hand-off: caller {} | of {} workers: {} ready, {} prepared, {} realtime | "
        "{} blocks dropped",
        outcome.wasRealtime ? "realtime" : "not realtime",
        handOffs.workers,
        handOffs.readyWorkers,
        handOffs.preparedWorkers,
        handOffs.realtimeWorkers,
        handOffs.dropped));
}
} // namespace

int main(int argc, char** argv)
{
    auto settings = Settings {};
    auto normalPriority = false;

    auto cli =
        Args::Parser {"GPUComputeLatencyBench",
                      "Times one small compute dispatch from input to output, "
                      "in microseconds. Exits 1 if any output is wrong or a "
                      "hand-off worker never starts."};
    cli.flag("--no-realtime", normalPriority, "leave the thread at normal priority");
    cli.option("--warmups", settings.warmUps, "untimed round trips per row")
        .atLeast(0);
    cli.option("--runs", settings.runs, "timed round trips per row").atLeast(1);
    cli.option("--deadline-percent",
               settings.deadlinePercent,
               "how much of the block period a \"same\" row waits")
        .atLeast(0);
    cli.option("--busy-threads",
               settings.busyThreads,
               "ordinary-priority threads spinning throughout")
        .atLeast(0);

    if (auto code = cli.exitCodeFor(cli.parse(argc, argv)))
        return *code;

    settings.realtime = !normalPriority;

    Console::print(Strings::format(
        "GPU compute latency in microseconds | {} warm-ups, {} runs per row | "
        "{} priority asked for",
        settings.warmUps,
        settings.runs,
        settings.realtime ? "realtime" : "normal"));
    Console::print(Strings::format(
        "\"next\" and \"same\": time inside RealtimeCompute::process() for the "
        "previous or the same block's result,\nby how the worker waits | \"same\" "
        "waits up to {}% of the period | \"cpu\": the worker's share of one core | "
        "{} busy threads",
        settings.deadlinePercent,
        settings.busyThreads));
    printHeader();

    const auto busyThreads = BusyThreads {settings.busyThreads};
    auto mismatches = 0;
    auto hasEveryWorker = true;

    for (auto frames: blockSizes)
    {
        const auto outcome = benchOnOwnThread(frames, settings);

        if (!outcome.hasDevice)
        {
            Console::print("No GPU device.");
            return 0;
        }

        if (settings.realtime && !outcome.wasRealtime)
            Console::print("The thread was refused realtime priority.");

        if (!outcome.canPrepare)
            Console::print("PreparedCompute is unavailable on this device: no "
                           "\"prepared wait\" or \"prepared spin\".");

        printHandOffThreads(outcome);

        mismatches += outcome.mismatches;
        hasEveryWorker =
            hasEveryWorker
            && outcome.handOffs.readyWorkers == outcome.handOffs.workers;
    }

    return mismatches > 0 || !hasEveryWorker ? 1 : 0;
}
