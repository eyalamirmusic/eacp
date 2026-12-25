#include <eacp/Core/App/Args.h>
#include <eacp/Core/Platform/ScopedAutoReleasePool.h>
#include <eacp/Core/Threads/Thread.h>
#include <eacp/Core/Utils/Time.h>
#include <eacp/GPU/GPU.h>

#include <chrono>
#include <cstring>
#include <optional>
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
    bool realtime = true;
};

enum class Pacing
{
    BackToBack,
    Paced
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
};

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
    const auto periodMs = processor.frames / sampleRate * 1000.0;
    auto input = Block(processor.frames);
    auto output = Block(processor.frames);
    auto result = Result {};
    auto clock = BlockClock {periodMs};

    for (auto round = 0; round < settings.warmUps + settings.runs; ++round)
    {
        auto pool = ScopedAutoReleasePool {};
        const auto gain = (float) (round % 7 + 2);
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

void printHeader()
{
    Console::print(Strings::format("{:<14} {:<12} {:>6} {:>8} {:>8} {:>8} {:>8} "
                                   "{:>8} {:>8} {:>7} {:>4}",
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
                                   "bad"));
}

void printRow(std::string_view path, Pacing pacing, int frames, const Result& result)
{
    const auto isPaced = pacing == Pacing::Paced;
    const auto& latencies = result.latencies;
    const auto microseconds = [&](double fraction)
    { return latencies.percentile(fraction) * 1000.0; };

    const auto late =
        isPaced ? Strings::format("{:.2f}%", 100.0 * result.late / latencies.size())
                : std::string {"-"};

    Console::print(Strings::format("{:<14} {:<12} {:>6} {:>8.0f} {:>8.1f} {:>8.1f} "
                                   "{:>8.1f} {:>8.1f} {:>8.1f} {:>7} {:>4}",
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
                                   result.mismatches));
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

struct Outcome
{
    bool hasDevice = false;
    bool canPrepare = false;
    int mismatches = 0;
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

    return outcome;
}

struct ThreadOutcome : Outcome
{
    bool wasRealtime = false;
};

ThreadOutcome benchOnOwnThread(int frames, const Settings& settings)
{
    auto options = Threads::ThreadOptions {"GPU Latency Bench"};

    if (settings.realtime)
        options.realtime = Threads::RealtimeOptions::forAudio(frames, sampleRate);

    auto outcome = ThreadOutcome {};
    auto thread = Threads::Thread(
        [&] { static_cast<Outcome&>(outcome) = benchBlockSize(frames, settings); },
        options);

    const auto wasRealtime = thread.isRealtime();
    thread.join();
    outcome.wasRealtime = wasRealtime;
    return outcome;
}
} // namespace

int main(int argc, char** argv)
{
    auto settings = Settings {};
    auto normalPriority = false;

    auto cli =
        Args::Parser {"GPUComputeLatencyBench",
                      "Times one small compute dispatch from input to output, "
                      "in microseconds. Exits 1 if any output is wrong."};
    cli.flag("--no-realtime", normalPriority, "leave the thread at normal priority");
    cli.option("--warmups", settings.warmUps, "untimed round trips per row")
        .atLeast(0);
    cli.option("--runs", settings.runs, "timed round trips per row").atLeast(1);

    if (auto code = cli.exitCodeFor(cli.parse(argc, argv)))
        return *code;

    settings.realtime = !normalPriority;

    Console::print(Strings::format(
        "GPU compute latency in microseconds | {} warm-ups, {} runs per row | "
        "{} priority asked for",
        settings.warmUps,
        settings.runs,
        settings.realtime ? "realtime" : "normal"));
    printHeader();

    auto mismatches = 0;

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

        mismatches += outcome.mismatches;
    }

    return mismatches > 0 ? 1 : 0;
}
