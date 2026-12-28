#include "RealtimeHandOff.h"

#include "../Utils/Logging.h"

#include <algorithm>
#include <cstring>
#include <exception>
#include <limits>

namespace eacp::Threads
{
namespace
{
using HandOffClock = std::chrono::steady_clock;

struct HandOffRequestHeader
{
    std::uint64_t sequence = 0;
};

struct HandOffResultHeader
{
    std::uint64_t sequence = 0;
    Time::Instant finished;
    bool succeeded = false;
};

constexpr auto handOffPayloadOffset = BlockRing::cacheLineBytes;

static_assert(sizeof(HandOffRequestHeader) <= handOffPayloadOffset);
static_assert(sizeof(HandOffResultHeader) <= handOffPayloadOffset);

int handOffInputOffset(const RealtimeHandOffOptions& options)
{
    constexpr auto line = BlockRing::cacheLineBytes;
    return handOffPayloadOffset + (options.parameterBytes + line - 1) / line * line;
}

int handOffRequestBytes(const RealtimeHandOffOptions& options)
{
    return handOffInputOffset(options) + options.inputBytes;
}

int handOffResultBytes(const RealtimeHandOffOptions& options)
{
    return handOffPayloadOffset + options.outputBytes;
}

int handOffMaxOutstandingResults(const RealtimeHandOffOptions& options)
{
    constexpr auto inNeitherRing = 1;
    constexpr auto beingWritten = 1;
    return options.latencyBlocks + options.capacity + inNeitherRing + beingWritten;
}

int handOffFallbackBlockBytes(const RealtimeHandOffOptions& options)
{
    return options.onMiss == HandOffMiss::Fallback ? handOffRequestBytes(options)
                                                   : 0;
}

int handOffFallbackBlockCount(const RealtimeHandOffOptions& options)
{
    return options.onMiss == HandOffMiss::Fallback ? options.latencyBlocks + 1 : 0;
}

int handOffFallbackOutputBytes(const RealtimeHandOffOptions& options)
{
    return options.onMiss == HandOffMiss::Fallback ? options.outputBytes : 0;
}

RealtimeHandOffOptions handOffWithinLimits(RealtimeHandOffOptions options)
{
    constexpr auto limit = std::numeric_limits<int>::max() / 4;

    options.inputBytes = std::clamp(options.inputBytes, 0, limit);
    options.outputBytes = std::clamp(options.outputBytes, 0, limit);
    options.parameterBytes = std::clamp(options.parameterBytes, 0, limit);
    options.latencyBlocks = std::clamp(options.latencyBlocks, 0, limit);
    options.capacity = std::clamp(options.capacity, 1, limit);

    if (!options.fallback)
        options.fallback = [](const HandOffBlock&) {};

    return options;
}

RealtimeHandOff::Processor
    handOffMakeProcessor(const RealtimeHandOff::MakeProcessor& makeProcessor)
{
    try
    {
        return makeProcessor();
    }
    catch (const std::exception& e)
    {
        LOG_ONCE("RealtimeHandOff: makeProcessor threw: ", e.what());
    }
    catch (...)
    {
        LOG_ONCE("RealtimeHandOff: makeProcessor threw an unknown exception");
    }

    return {};
}

bool handOffProcess(const RealtimeHandOff::Processor& process,
                    const HandOffBlock& block)
{
    try
    {
        return process(block);
    }
    catch (const std::exception& e)
    {
        LOG_ONCE("RealtimeHandOff: processor threw: ", e.what());
    }
    catch (...)
    {
        LOG_ONCE("RealtimeHandOff: processor threw an unknown exception");
    }

    return false;
}

template <typename Header>
Header handOffReadHeader(Span<const std::uint8_t> record) noexcept
{
    auto header = Header {};
    std::memcpy(&header, record.data(), sizeof(Header));
    return header;
}

template <typename Header>
void handOffWriteHeader(Span<std::uint8_t> record, const Header& header) noexcept
{
    std::memcpy(record.data(), &header, sizeof(Header));
}

void handOffZero(Span<std::uint8_t> bytes) noexcept
{
    std::fill(bytes.begin(), bytes.end(), std::uint8_t {0});
}

void handOffCopyPadded(Span<const std::uint8_t> source,
                       Span<std::uint8_t> destination) noexcept
{
    auto count = std::min(source.end() - source.begin(),
                          destination.end() - destination.begin());

    std::copy_n(source.begin(), count, destination.begin());
    std::fill(destination.begin() + count, destination.end(), std::uint8_t {0});
}

void handOffWriteRequest(const RealtimeHandOffOptions& options,
                         Span<std::uint8_t> record,
                         std::uint64_t sequence,
                         Span<const std::uint8_t> input,
                         Span<const std::uint8_t> parameters) noexcept
{
    handOffWriteHeader(record, HandOffRequestHeader {sequence});
    handOffCopyPadded(parameters,
                      record.subspan(handOffPayloadOffset, options.parameterBytes));
    handOffCopyPadded(
        input, record.subspan(handOffInputOffset(options), options.inputBytes));
}

HandOffBlock handOffBlockOf(const RealtimeHandOffOptions& options,
                            Span<const std::uint8_t> request,
                            Span<std::uint8_t> output) noexcept
{
    return {
        .input = request.subspan(handOffInputOffset(options), options.inputBytes),
        .parameters = request.subspan(handOffPayloadOffset, options.parameterBytes),
        .output = output};
}
} // namespace

RealtimeHandOff::RealtimeHandOff(const RealtimeHandOffOptions& optionsToUse,
                                 const MakeProcessor& makeProcessor)
    : options(handOffWithinLimits(optionsToUse))
    , requests(handOffRequestBytes(options), options.capacity)
    , results(handOffResultBytes(options), handOffMaxOutstandingResults(options))
    , fallbackBlocks(handOffFallbackBlockBytes(options),
                     handOffFallbackBlockCount(options))
    , fallbackOutput(handOffFallbackOutputBytes(options), 1)
    , worker(options.thread)
{
    submissions.resize(options.latencyBlocks + 1, Submission::None);
    lastFresh.resize(options.outputBytes, std::uint8_t {0});

    worker.start([this, makeProcessor] { runWorker(makeProcessor); });
}

RealtimeHandOff::~RealtimeHandOff()
{
    stopping.store(true, std::memory_order_release);
    wakeWorker();
    worker.join();
}

bool RealtimeHandOff::isReady() const noexcept
{
    return ready.load(std::memory_order_acquire);
}

std::optional<Time::Instant> RealtimeHandOff::lastFreshFinished() const noexcept
{
    return freshFinished;
}

std::uint64_t RealtimeHandOff::missedBlocks() const noexcept
{
    return missed.load(std::memory_order_relaxed);
}

std::uint64_t RealtimeHandOff::droppedBlocks() const noexcept
{
    return dropped.load(std::memory_order_relaxed);
}

bool RealtimeHandOff::isWorkerRealtime() const
{
    return worker.isRealtime();
}

bool RealtimeHandOff::isWorkerAsleep() const noexcept
{
    return requests.isEmpty()
           && workerState.load(std::memory_order_acquire) == workerAsleep;
}

HandOffResult RealtimeHandOff::exchange(Span<const std::uint8_t> input,
                                        Span<const std::uint8_t> parameters,
                                        Span<std::uint8_t> output)
{
    if (options.onMiss == HandOffMiss::Fallback)
        rememberForFallback(input, parameters);

    submissionOf(sequence) = submit(input, parameters);
    auto isFresh = takeDueResult(output);
    ++sequence;

    if (isFresh)
        return HandOffResult::Fresh;

    answerMiss(output);
    return HandOffResult::Missed;
}

void RealtimeHandOff::rememberForFallback(
    Span<const std::uint8_t> input, Span<const std::uint8_t> parameters) noexcept
{
    if (fallbackBlocks.nextWritable().empty())
        fallbackBlocks.commitRead();

    handOffWriteRequest(
        options, fallbackBlocks.nextWritable(), sequence, input, parameters);
    fallbackBlocks.commitWrite();
}

RealtimeHandOff::Submission
    RealtimeHandOff::submit(Span<const std::uint8_t> input,
                            Span<const std::uint8_t> parameters) noexcept
{
    if (!isReady())
        return Submission::None;

    auto record = requests.nextWritable();

    if (record.empty())
    {
        dropped.fetch_add(1, std::memory_order_relaxed);
        return Submission::Dropped;
    }

    handOffWriteRequest(options, record, sequence, input, parameters);
    requests.commitWrite();
    wakeWorker();
    return Submission::Queued;
}

bool RealtimeHandOff::takeDueResult(Span<std::uint8_t> output) noexcept
{
    auto latency = static_cast<std::uint64_t>(options.latencyBlocks);

    if (sequence < latency)
        return false;

    auto dueSequence = sequence - latency;
    auto submission = submissionOf(dueSequence);

    if (submission == Submission::None)
        return false;

    auto record = submission == Submission::Queued ? waitForResult(dueSequence)
                                                   : nextResultFrom(dueSequence);
    auto header = record.empty() ? HandOffResultHeader {}
                                 : handOffReadHeader<HandOffResultHeader>(record);
    auto hasArrived = !record.empty() && header.sequence == dueSequence;
    auto isFresh = hasArrived && header.succeeded;

    if (isFresh)
    {
        auto result = record.subspan(handOffPayloadOffset, options.outputBytes);
        handOffCopyPadded(result, output);
        freshFinished = header.finished;

        if (options.onMiss == HandOffMiss::RepeatLast)
            handOffCopyPadded(result, lastFresh);
    }
    else
    {
        missed.fetch_add(1, std::memory_order_relaxed);
    }

    if (hasArrived)
        results.commitRead();

    return isFresh;
}

Span<const std::uint8_t>
    RealtimeHandOff::nextResultFrom(std::uint64_t dueSequence) noexcept
{
    auto record = results.nextReadable();

    while (!record.empty()
           && handOffReadHeader<HandOffResultHeader>(record).sequence < dueSequence)
    {
        results.commitRead();
        record = results.nextReadable();
    }

    return record;
}

Span<const std::uint8_t>
    RealtimeHandOff::waitForResult(std::uint64_t dueSequence) noexcept
{
    auto record = nextResultFrom(dueSequence);

    if (!record.empty() || options.deadline <= HandOffClock::duration::zero())
        return record;

    auto start = HandOffClock::now();

    while (record.empty() && HandOffClock::now() - start < options.deadline)
    {
        spinPause();
        record = nextResultFrom(dueSequence);
    }

    return record;
}

void RealtimeHandOff::answerMiss(Span<std::uint8_t> output)
{
    switch (options.onMiss)
    {
        case HandOffMiss::RepeatLast:
            handOffCopyPadded(lastFresh, output);
            break;

        case HandOffMiss::Silence:
            handOffZero(output);
            break;

        case HandOffMiss::Fallback:
            runFallback(output);
            break;
    }
}

void RealtimeHandOff::runFallback(Span<std::uint8_t> output)
{
    auto isAnyBlockDue = fallbackBlocks.nextWritable().empty();

    if (!isAnyBlockDue)
    {
        handOffZero(output);
        return;
    }

    auto result = fallbackOutput.nextWritable().subspan(0, options.outputBytes);
    options.fallback(handOffBlockOf(options, fallbackBlocks.nextReadable(), result));
    handOffCopyPadded(result, output);
}

RealtimeHandOff::Submission&
    RealtimeHandOff::submissionOf(std::uint64_t blockSequence) noexcept
{
    auto count = static_cast<std::uint64_t>(options.latencyBlocks) + 1;
    return submissions[static_cast<int>(blockSequence % count)];
}

void RealtimeHandOff::wakeWorker() noexcept
{
    std::atomic_thread_fence(std::memory_order_seq_cst);

    if (workerState.load(std::memory_order_relaxed) != workerAsleep)
        return;

    workerState.store(workerAwake, std::memory_order_release);
    workerState.notify_one();
}

void RealtimeHandOff::runWorker(const MakeProcessor& makeProcessor)
{
    auto process = handOffMakeProcessor(makeProcessor);

    if (!process)
        return;

    ready.store(true, std::memory_order_release);

    while (waitForRequest())
        processNext(process);
}

bool RealtimeHandOff::waitForRequest() noexcept
{
    while (!stopping.load(std::memory_order_acquire))
    {
        if (spinForRequest())
            return true;

        sleepUntilWoken();
    }

    return false;
}

bool RealtimeHandOff::spinForRequest() const noexcept
{
    if (hasRequest())
        return true;

    if (options.workerSpin <= HandOffClock::duration::zero())
        return false;

    auto start = HandOffClock::now();

    while (!stopping.load(std::memory_order_relaxed)
           && HandOffClock::now() - start < options.workerSpin)
    {
        spinPause();

        if (hasRequest())
            return true;
    }

    return false;
}

void RealtimeHandOff::sleepUntilWoken() noexcept
{
    workerState.store(workerAsleep, std::memory_order_release);
    std::atomic_thread_fence(std::memory_order_seq_cst);

    if (!hasRequest() && !stopping.load(std::memory_order_relaxed))
        workerState.wait(workerAsleep, std::memory_order_acquire);

    workerState.store(workerAwake, std::memory_order_relaxed);
}

void RealtimeHandOff::processNext(const Processor& process)
{
    auto request = requests.nextReadable();
    auto result = results.nextWritable();
    assert(!result.empty());

    auto block = handOffBlockOf(
        options, request, result.subspan(handOffPayloadOffset, options.outputBytes));

    auto header = HandOffResultHeader {};
    header.sequence = handOffReadHeader<HandOffRequestHeader>(request).sequence;
    header.succeeded = handOffProcess(process, block);
    header.finished = Time::Instant::now();
    handOffWriteHeader(result, header);

    requests.commitRead();
    results.commitWrite();
}

bool RealtimeHandOff::hasRequest() const noexcept
{
    return !requests.nextReadable().empty();
}
} // namespace eacp::Threads
