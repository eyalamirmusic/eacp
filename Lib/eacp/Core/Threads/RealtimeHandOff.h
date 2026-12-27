#pragma once

#include "BlockRing.h"
#include "Thread.h"

#include "../Utils/Instant.h"

#include <chrono>
#include <optional>

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324)
#endif

namespace eacp::Threads
{
// Always the sizes the options give; each span starts on a cache line and none
// overlap.
struct HandOffBlock
{
    Span<const std::uint8_t> input;
    Span<const std::uint8_t> parameters;

    // Holds leftovers from an earlier block until written.
    Span<std::uint8_t> output;
};

// What answers a due block that has no result: the last fresh output (zeros
// before the first), zeros, or RealtimeHandOffOptions::fallback. No block is due
// in the first latencyBlocks calls, which give zeros.
enum class HandOffMiss
{
    RepeatLast,
    Silence,
    Fallback
};

enum class HandOffResult
{
    Fresh,
    Missed
};

struct RealtimeHandOffOptions
{
    // Fixed for every block.
    int inputBytes = 0;
    int outputBytes = 0;
    int parameterBytes = 0;

    // How many calls after its own a block's result is due; 0 is the same call.
    int latencyBlocks = 1;

    // How long exchange() may spin for the result that is due.
    std::chrono::nanoseconds deadline {0};

    HandOffMiss onMiss = HandOffMiss::RepeatLast;

    // Runs inside exchange(), on the block that is due: the one passed in
    // latencyBlocks calls earlier.
    std::function<void(const HandOffBlock&)> fallback = [](const HandOffBlock&) {};

    // Requests that may be queued, the one being processed included.
    int capacity = 4;

    // How long an idle worker spins before it sleeps. Keep it well under the
    // block period: a realtime worker that spun whole periods on macOS missed
    // most of its blocks.
    std::chrono::nanoseconds workerSpin {0};

    ThreadOptions thread {.name = "EACP Hand-Off"};
};

// Trades fixed-size blocks between one realtime caller and a worker thread.
class RealtimeHandOff
{
public:
    // False or an exception when the block failed, which makes its result a miss.
    using Processor = std::function<bool(const HandOffBlock&)>;

    // Runs on the worker thread, where the processor is also called and
    // destroyed. An empty processor or an exception leaves the hand-off never
    // ready.
    using MakeProcessor = std::function<Processor()>;

    RealtimeHandOff(const RealtimeHandOffOptions& optionsToUse,
                    const MakeProcessor& makeProcessor);

    // Finishes the block being processed and abandons those still queued.
    ~RealtimeHandOff();

    RealtimeHandOff(const RealtimeHandOff&) = delete;
    RealtimeHandOff& operator=(const RealtimeHandOff&) = delete;

    // Any thread. Stays false where threads do not exist.
    [[nodiscard]] bool isReady() const noexcept;

    // One realtime thread; never allocates, locks or blocks. The spans may
    // overlap; one of another size than the options' is cut or zero-padded.
    HandOffResult exchange(Span<const std::uint8_t> input,
                           Span<const std::uint8_t> parameters,
                           Span<std::uint8_t> output);

    // The thread that calls exchange(). When the worker finished the output of
    // the last Fresh result; empty before the first.
    [[nodiscard]] std::optional<Time::Instant> lastFreshFinished() const noexcept;

    // Any thread. Blocks passed in while ready whose result was missing or had
    // failed when it was due. Blocks passed in before that are not counted.
    [[nodiscard]] std::uint64_t missedBlocks() const noexcept;

    // Any thread. Blocks the worker never saw, its queue being full.
    [[nodiscard]] std::uint64_t droppedBlocks() const noexcept;

    [[nodiscard]] bool isWorkerRealtime() const;

    // Any thread. Once ready, and between calls to exchange(), true means every
    // queued block has been processed.
    [[nodiscard]] bool isWorkerAsleep() const noexcept;

private:
    enum class Submission : std::uint8_t
    {
        None,
        Queued,
        Dropped
    };

    enum WorkerState : std::uint32_t
    {
        workerAwake,
        workerAsleep
    };

    Submission submit(Span<const std::uint8_t> input,
                      Span<const std::uint8_t> parameters) noexcept;
    bool takeDueResult(Span<std::uint8_t> output) noexcept;
    Span<const std::uint8_t> nextResultFrom(std::uint64_t dueSequence) noexcept;
    Span<const std::uint8_t> waitForResult(std::uint64_t dueSequence) noexcept;
    void rememberForFallback(Span<const std::uint8_t> input,
                             Span<const std::uint8_t> parameters) noexcept;
    void answerMiss(Span<std::uint8_t> output);
    void runFallback(Span<std::uint8_t> output);
    Submission& submissionOf(std::uint64_t blockSequence) noexcept;
    void wakeWorker() noexcept;

    void runWorker(const MakeProcessor& makeProcessor);
    bool waitForRequest() noexcept;
    bool spinForRequest() const noexcept;
    void sleepUntilWoken() noexcept;
    void processNext(const Processor& process);
    bool hasRequest() const noexcept;

    RealtimeHandOffOptions options;
    BlockRing requests;
    BlockRing results;

    BlockRing fallbackBlocks;
    BlockRing fallbackOutput;

    std::uint64_t sequence = 0;
    Vector<Submission> submissions;
    Vector<std::uint8_t> lastFresh;
    std::optional<Time::Instant> freshFinished;

    std::atomic<std::uint64_t> missed {0};
    std::atomic<std::uint64_t> dropped {0};

    alignas(BlockRing::cacheLineBytes) std::atomic<bool> ready {false};
    std::atomic<bool> stopping {false};
    std::atomic<std::uint32_t> workerState {workerAwake};

    Thread worker;
};
} // namespace eacp::Threads

#if defined(_MSC_VER)
#pragma warning(pop)
#endif
