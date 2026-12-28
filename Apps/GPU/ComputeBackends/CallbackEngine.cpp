#include "CallbackEngine.h"
#include "AllocationWatch.h"

#include <optional>

namespace ComputeBackendsDemo
{
namespace
{
constexpr auto recordCapacity = 8192;

Time::Instant after(Time::Instant instant, Time::Nanoseconds duration)
{
    return {instant.nanoseconds + duration.count};
}
} // namespace

CallbackEngine::CallbackEngine(const CallbackEngineOptions& optionsToUse)
    : options(optionsToUse)
    , records(sizeof(BlockRecord), recordCapacity)
{
}

CallbackEngine::~CallbackEngine()
{
    stop();
}

void CallbackEngine::setCost(std::uint32_t newCost)
{
    cost.store(newCost, std::memory_order_relaxed);
}

std::uint64_t CallbackEngine::callbackHeapCalls() const
{
    return heapCalls.load(std::memory_order_relaxed);
}

SessionReport CallbackEngine::apply(const Selection& selection)
{
    const auto& format = selection.format;
    auto parameters = KernelParameters {
        .elementCount = (std::uint32_t) format.elements, .cost = selection.cost};

    auto report = SessionReport {
        .session = ++lastSession,
        .period = format.period,
        .agreement = checkAgreement(
            selection.kernel, selection.backend.units, format, parameters)};

    auto next = makeOwned<Session>();
    next->id = report.session;
    next->backendKind = selection.backend.kind;
    next->format = format;
    next->backend =
        makeBackend(selection.backend, selection.kernel, format, parameters);
    next->input = makeInputBlock(format.elements);
    next->output.resize(format.elements);

    report.isRunning = waitUntilReady(*next->backend);
    report.latencyBlocks = next->backend->latencyBlocks();
    report.path = next->backend->describe();

    if (!report.isRunning)
    {
        stop();
        live.reset();
        return report;
    }

    report.plan = next->backend->describePlan();
    publish(std::move(next));
    report.isCallbackRealtime = thread.isRealtime();
    return report;
}

void CallbackEngine::publish(OwningPointer<Session> next)
{
    auto keepsPeriod =
        thread.isJoinable() && live->format.period == next->format.period;

    if (!keepsPeriod)
        stop();

    incoming.store(next.get(), std::memory_order_release);

    if (!keepsPeriod)
        start(next->format);

    while (incoming.load(std::memory_order_acquire) != nullptr)
        Time::sleepMS(1);

    live = std::move(next);
}

void CallbackEngine::start(const BlockFormat& format)
{
    thread.setOptions({.name = "ComputeBackends Callback",
                       .realtime = Threads::RealtimeOptions::forAudio(
                           1, 1.0 / format.period.seconds())});
    thread.start([this] { runCallbacks(); });
}

void CallbackEngine::stop()
{
    if (!thread.isJoinable())
        return;

    stopping.store(true, std::memory_order_release);
    thread.join();
    stopping.store(false, std::memory_order_release);
    current = nullptr;
}

void CallbackEngine::runCallbacks()
{
    auto watch = std::optional<AllocationWatch> {};

    if (options.watchesAllocations)
        watch.emplace(heapCalls);

    takeIncoming();
    auto tick = Time::Instant::now();

    while (!stopping.load(std::memory_order_acquire))
    {
        sleeper.waitUntil(tick);
        auto record = BlockRecord {.wakeLatenessMs =
                                       (Time::Instant::now() - tick).milliseconds()};
        takeIncoming();

        auto began = Time::Instant::now();
        auto isResultGiven = runBlock(record);
        auto ended = Time::Instant::now();

        auto period = current->format.period;
        auto ticksOverrun = (ended - tick).count / period.count;
        current->missedDeadlines += (std::uint64_t) ticksOverrun;
        tick = after(tick, {period.count * (ticksOverrun + 1)});

        record.callbackMs = (ended - began).milliseconds();
        record.missedDeadlines = current->missedDeadlines;

        const auto& backend = *current->backend;
        pushAwaited(isResultGiven ? backend.lastResultFinished() : std::nullopt);
        awaited = AwaitedBlock {.record = record, .began = began};

        if (backend.latencyBlocks() == 0)
            pushAwaited(isResultGiven ? std::optional {ended} : std::nullopt);
    }

    pushAwaited({});
}

void CallbackEngine::takeIncoming()
{
    if (auto* next = incoming.load(std::memory_order_acquire))
    {
        pushAwaited({});
        current = next;
        incoming.store(nullptr, std::memory_order_release);
    }
}

bool CallbackEngine::runBlock(BlockRecord& record)
{
    auto parameters =
        KernelParameters {.elementCount = (std::uint32_t) current->format.elements,
                          .cost = cost.load(std::memory_order_relaxed)};

    auto isResultGiven =
        current->backend->process(current->input, parameters, current->output);

    record.session = current->id;
    record.cost = parameters.cost;
    record.backend = current->backendKind;
    record.periodMs = current->format.period.milliseconds();
    record.missedBlocks = current->backend->missedBlocks();
    return isResultGiven;
}

void CallbackEngine::pushAwaited(std::optional<Time::Instant> finished)
{
    if (!awaited)
        return;

    auto record = awaited->record;
    record.isReadySeen = finished.has_value();

    if (finished)
        record.readyMs = (*finished - awaited->began).milliseconds();

    push(record);
    awaited.reset();
}

void CallbackEngine::push(const BlockRecord& record)
{
    auto bytes = records.nextWritable();

    if (bytes.empty())
        return;

    std::memcpy(bytes.data(), &record, sizeof(record));
    records.commitWrite();
}
} // namespace ComputeBackendsDemo
