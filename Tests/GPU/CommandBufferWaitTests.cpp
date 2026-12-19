#include "Buffers.h"
#include "CommandBufferCommon.h"

#include <eacp/Core/Utils/Time.h>

#include <algorithm>
#include <optional>
#include <string>

// CommandBuffer::submit/wait/isComplete and the read scoped to one submission.
//
// What is being pinned is the scope rather than the speed: a wait that reached
// past this command buffer would still give the right numbers, so every case
// here that could pass by accident is paired with a second command buffer whose
// work is still running. The last of them is the shape a step-by-step loop
// takes - record and submit step k+1, then wait for step k and read it - and it
// is the one that fails if wait() ever waits for the newest submission again.
//
// The last case is about Buffer::update rather than about scope: a host write
// into a buffer a kernel is still filling is ordered by update() and by nothing
// else, and the kernel it races is slow enough that an unordered write loses.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace CommandBufferWaitTests
{
namespace
{
constexpr auto floatBytes = (int) sizeof(float);

constexpr auto elementCount = 1 << 12;
constexpr auto stepCount = 8;

// Slow enough to still be running while another command buffer is waited on,
// and no larger than it has to be for that: sized from how long a small
// dispatch takes, so a software device runs a sliver of a GPU's share.
constexpr auto slowIterations = 512;
constexpr auto calibrationElements = 1 << 14;
constexpr auto mostSlowElements = 1 << 20;
constexpr auto slowDispatchMilliseconds = 50.0;

// Step k adds one to what step k-1 left, so the chain is a dependency across
// command buffers and a slot read from the wrong submission is off by a whole
// number rather than by a rounding.
struct ChainKernel final : ComputeProgram
{
    ChainKernel() { compile(); }

    void define() override
    {
        auto at = step + threadId();
        write(slots, at, slots[at - 1u] + 1.0f);
    }

    Uniform<OutputBuffer> slots;
    Uniform<UInt> step;

    EACP_SHADER(slots, step)
};

struct SlowKernel final : ComputeProgram
{
    SlowKernel() { compile(); }

    void define() override
    {
        auto id = threadId();
        auto total = var(0.f);
        auto i = var(0);

        loop(i < slowIterations,
             [&]
             {
                 total += sin(toFloat(id + toUInt(i)));
                 i += 1;
             });

        write(output, id, total);
    }

    Uniform<OutputBuffer> output;

    EACP_SHADER(output)
};

void dispatchSlowKernel(CommandBuffer& commands, SlowKernel& kernel, int elements)
{
    auto pass = commands.beginCompute();
    pass.dispatch(kernel, elements);
}

int measureSlowElements()
{
    auto& device = Device::shared();
    auto output = outputBuffer<float>(calibrationElements);

    auto kernel = SlowKernel {};
    kernel.output = output;
    kernel.prepare();

    const auto milliseconds = Time::millisecondsPerRun(
        1,
        2,
        [&]
        {
            auto commands = device.makeCommandBuffer();
            dispatchSlowKernel(commands, kernel, calibrationElements);
            commands.submit();
            commands.wait();
        });

    const auto scaled = calibrationElements * slowDispatchMilliseconds
                        / std::max(milliseconds, 0.001);
    const auto clamped =
        std::clamp(scaled, (double) calibrationElements, (double) mostSlowElements);

    return (int) clamped & ~63;
}

int slowElements()
{
    static const auto elements = measureSlowElements();
    return elements;
}

// The other half of every case here: work handed to the same queue and left
// running, so a wait that is not scoped to one command buffer waits for this.
void dispatchSlowWork(CommandBuffer& commands, SlowKernel& kernel)
{
    dispatchSlowKernel(commands, kernel, slowElements());
}
} // namespace

// The trivial pairings, and the two answers a buffer that never reached the
// queue has to give: wait() returns, and isComplete() says no rather than yes.
auto tCommittedBufferIsComplete =
    test("CommandBufferWait/committedBufferIsComplete") = []
{
    auto& device = Device::shared();

    if (!device.isValid())
        return;

    auto never = device.makeCommandBuffer();
    never.wait();
    check(!never.isComplete());

    auto output = outputBuffer<float>(elementCount);

    auto kernel = HalfRampKernel {};
    kernel.output = output;
    kernel.prepare();

    auto commands = device.makeCommandBuffer();
    check(!commands.isComplete());

    {
        auto pass = commands.beginCompute();
        pass.dispatch(kernel, elementCount);
    }

    commands.commit();
    check(commands.isComplete());

    // Already finished, so this is the case that has to return rather than
    // block on a fence that has long since passed.
    commands.wait();
    check(commands.isComplete());
};

// submit() hands the work over and says nothing; wait() and the scoped read are
// the completion half. The slow buffer behind it is what makes the read a
// statement about scope: everything it returns was written before it.
auto tScopedReadSeesTheKernelsWrite =
    test("CommandBufferWait/scopedReadSeesTheKernelsWrite") = []
{
    auto& device = Device::shared();

    if (!device.isValid())
        return;

    auto output = outputBuffer<float>(elementCount);
    auto slowOutput = outputBuffer<float>(slowElements());

    auto kernel = HalfRampKernel {};
    kernel.output = output;
    kernel.prepare();

    auto slow = SlowKernel {};
    slow.output = slowOutput;
    slow.prepare();

    auto commands = device.makeCommandBuffer();

    {
        auto pass = commands.beginCompute();
        pass.dispatch(kernel, elementCount);
    }

    commands.submit();

    auto trailing = device.makeCommandBuffer();
    dispatchSlowWork(trailing, slow);
    trailing.submit();

    commands.wait();
    check(commands.isComplete());

    auto values = Vector<float>(elementCount);
    commands.read(output, values.data(), floatBytes * elementCount);

    for (auto i = 0; i < elementCount; ++i)
        check(values[i] == (float) i * 0.5f);

    // The offset form, over the same finished work.
    auto one = 0.f;
    commands.read(output, &one, floatBytes, floatBytes * 7);
    check(one == 3.5f);

    trailing.wait();
};

// commitAsync() and wait() are a supported pairing: the Async settles on the
// message thread, and the wait is what a caller that is not turning it uses.
auto tAsyncCommitCanBeWaitedOn =
    test("CommandBufferWait/asyncCommitCanBeWaitedOn") = []
{
    auto& device = Device::shared();

    if (!device.isValid())
        return;

    auto output = outputBuffer<float>(elementCount);

    auto kernel = HalfRampKernel {};
    kernel.output = output;
    kernel.prepare();

    auto commands = device.makeCommandBuffer();

    {
        auto pass = commands.beginCompute();
        pass.dispatch(kernel, elementCount);
    }

    auto finished = commands.commitAsync();

    commands.wait();
    check(commands.isComplete());

    auto values = Vector<float>(elementCount);
    commands.read(output, values.data(), floatBytes * elementCount);
    check(values[elementCount - 1] == (float) (elementCount - 1) * 0.5f);

    // And the promise still settles once the loop turns, the wait having taken
    // nothing away from it.
    finished.waitFor(Time::MS {5000});
    check(finished.isResolved());
};

// The shape a step-by-step loop takes: step k+1 is recorded and submitted
// before the CPU asks the GPU for step k, so the two overlap. Every step's slot
// is read back, and a read that saw an earlier submission's state - or one that
// waited for the whole queue and so could never have overlapped - shows up as a
// wrong number here rather than as a slower run.
auto tPipelinedStepsReadEverySlot =
    test("CommandBufferWait/pipelinedStepsReadEverySlot") = []
{
    auto& device = Device::shared();

    if (!device.isValid())
        return;

    auto chain = storageBufferOf(filled(stepCount, 0.f));

    auto kernel = ChainKernel {};
    kernel.slots = chain;
    kernel.prepare();

    // In place, because a CommandBuffer is neither copyable nor movable, and
    // two is all a loop one step behind itself ever holds.
    std::optional<CommandBuffer> inFlight[2];

    auto results = Vector<float>(stepCount);

    const auto readStep = [&](int step)
    {
        inFlight[step % 2]->read(
            chain, &results[step], floatBytes, floatBytes * step);
    };

    for (auto step = 1; step < stepCount; ++step)
    {
        kernel.step = (unsigned) step;

        auto& commands = inFlight[step % 2].emplace(device);

        {
            auto pass = commands.beginCompute();
            pass.dispatch(kernel, 1);
        }

        commands.submit();

        if (step > 1)
            readStep(step - 1);
    }

    readStep(stepCount - 1);

    for (auto step = 1; step < stepCount; ++step)
        check(results[step] == (float) step);
};

// Two in flight, and the *first* is the one waited on. The second is long work
// submitted after it, so a read that came back with the right numbers only
// because it waited for the whole queue would have had to wait for that too.
auto tFirstIsReadableWhileSecondRuns =
    test("CommandBufferWait/firstIsReadableWhileSecondRuns") = []
{
    auto& device = Device::shared();

    if (!device.isValid())
        return;

    auto output = outputBuffer<float>(elementCount);
    auto slowOutput = outputBuffer<float>(slowElements());

    auto kernel = HalfRampKernel {};
    kernel.output = output;
    kernel.prepare();

    auto slow = SlowKernel {};
    slow.output = slowOutput;
    slow.prepare();

    auto first = device.makeCommandBuffer();

    {
        auto pass = first.beginCompute();
        pass.dispatch(kernel, elementCount);
    }

    first.submit();

    auto second = device.makeCommandBuffer();
    dispatchSlowWork(second, slow);
    second.submit();

    auto values = Vector<float>(elementCount);
    first.read(output, values.data(), floatBytes * elementCount);

    for (auto i = 0; i < elementCount; ++i)
        check(values[i] == (float) i * 0.5f);

    // Left running is not left leaking: the second is drained before the
    // buffers it writes go out of scope.
    second.wait();
    check(second.isComplete());
};

// One labelled pass per kernel is what profiling a net looks like, and forty of
// them is well past the sixteen the pool used to hold.
auto tFortyLabelledPassesAreTimed =
    test("CommandBufferWait/fortyLabelledPassesAreTimed") = []
{
    auto& device = Device::shared();

    if (!device.isValid())
        return;

    constexpr auto labelledPasses = 40;

    auto output = outputBuffer<float>(elementCount);

    auto kernel = HalfRampKernel {};
    kernel.output = output;
    kernel.prepare();

    auto commands = device.makeCommandBuffer();

    for (auto pass = 0; pass < labelledPasses; ++pass)
    {
        auto timed = commands.beginCompute(Strings::concat("pass", pass));
        timed.dispatch(kernel, elementCount);
    }

    commands.commit();

    const auto& timings = commands.timings();

    if (!commands.supportsPassTimings())
        return;

    check(timings.passes.size() == labelledPasses);
    check(timings.passes[0].label == "pass0");
    check(timings.passes[labelledPasses - 1].label
          == Strings::concat("pass", labelledPasses - 1));

    for (const auto& pass: timings.passes)
        check(pass.milliseconds > 0.0);
};

// A host write against a kernel that is still writing the same buffer. The
// write is issued the instant after the submit, so on an unordered update it
// lands first and the kernel paints over it; update() waits for the submission
// and the host's bytes are the ones left standing.
//
// The marker is a value the kernel cannot produce - it sums at most a few
// hundred sines - so a slot holding it came from the host and a slot that does
// not came from the kernel, with nothing in between to be unsure about.
auto tHostUpdateWinsOverAnInFlightKernel =
    test("CommandBufferWait/aHostUpdateWinsOverAnInFlightKernel") = []
{
    auto& device = Device::shared();

    if (!device.isValid())
        return;

    constexpr auto markerCount = 1 << 10;
    constexpr auto marker = 4242.0f;

    auto output = outputBuffer<float>(slowElements());

    auto slow = SlowKernel {};
    slow.output = output;
    slow.prepare();

    auto commands = device.makeCommandBuffer();

    dispatchSlowWork(commands, slow);
    commands.submit();

    auto markers = filled(markerCount, marker);

    output.update(markers.data(), (std::int64_t) floatBytes * markerCount);

    commands.wait();

    auto values = Vector<float>(markerCount);
    commands.read(output, values.data(), (std::int64_t) floatBytes * markerCount);

    for (auto i = 0; i < markerCount; ++i)
        check(values[i] == marker);
};

// The scoped twin, and the case Buffer::update cannot serve: the host writes a
// buffer the *first* command buffer filled, while a second and longer one
// submitted after it is still running. Buffer::update would wait for that
// second one too, which is the overlap a pipelined loop exists for;
// CommandBuffer::update waits for its own and returns.
//
// The markers say the write landed after the kernel that was filling those
// bytes, and that is a guarantee checked on every attempt. The trailing buffer
// still being incomplete says the wait did not reach past this one, and that is
// only likely: it is several times the work, submitted behind it, but nothing
// stops a loaded machine from descheduling this thread - or a virtualised GPU
// from reporting the first completion late - for as long as the trailing work
// takes. So an attempt that finds it finished proves nothing either way and is
// run again; an update that waited for the queue finds it finished every time.
//
// Every push makes one cheap attempt, which checks the markers and the scope
// when it sees the overlap; the attempts that make a missing overlap a
// failure run nightly, as CommandBufferWaitOverlap.
namespace
{
struct ScopedUpdateProbes
{
    static constexpr auto markerCount = 1 << 10;
    static constexpr auto marker = 777.0f;

    ScopedUpdateProbes()
    {
        slow.output = output;
        slow.prepare();
        trailingSlow.output = trailingOutput;
        trailingSlow.prepare();
    }

    bool updateFoundTrailingStillRunning(int trailingPasses)
    {
        auto commands = device.makeCommandBuffer();
        dispatchSlowWork(commands, slow);
        commands.submit();

        auto trailing = device.makeCommandBuffer();

        for (auto pass = 0; pass < trailingPasses; ++pass)
            dispatchSlowWork(trailing, trailingSlow);

        trailing.submit();

        commands.update(
            output, markers.data(), (std::int64_t) floatBytes * markerCount);

        const auto trailingWasRunning = !trailing.isComplete();

        check(commands.isComplete());

        auto values = Vector<float>(markerCount);
        commands.read(
            output, values.data(), (std::int64_t) floatBytes * markerCount);

        for (auto i = 0; i < markerCount; ++i)
            check(values[i] == marker);

        trailing.wait();

        return trailingWasRunning;
    }

    // The same pair with a plain wait(), which needs nothing of update(): a
    // device that never reports the first done while the second still runs
    // (Honeykrisp signals them together) leaves nothing here to tell apart.
    bool waitFoundTrailingStillRunning(int trailingPasses)
    {
        auto commands = device.makeCommandBuffer();
        dispatchSlowWork(commands, slow);
        commands.submit();

        auto trailing = device.makeCommandBuffer();

        for (auto pass = 0; pass < trailingPasses; ++pass)
            dispatchSlowWork(trailing, trailingSlow);

        trailing.submit();
        commands.wait();

        const auto trailingWasRunning = !trailing.isComplete();
        trailing.wait();

        return trailingWasRunning;
    }

    Device& device = Device::shared();
    Buffer output = outputBuffer<float>(slowElements());
    Buffer trailingOutput = outputBuffer<float>(slowElements());
    SlowKernel slow;
    SlowKernel trailingSlow;
    Vector<float> markers = filled(markerCount, marker);
};
} // namespace

// One trailing pass rather than four: on a software device every pass is a
// sizeable share of a second, and one still outlasts an update scoped right.
auto tScopedUpdateWaitsForOneBufferOnly =
    test("CommandBufferWait/aScopedUpdateWaitsForOneBufferOnly") = []
{
    if (!Device::shared().isValid())
        return;

    auto probes = ScopedUpdateProbes {};

    if (!probes.updateFoundTrailingStillRunning(1))
        LOG("CommandBufferWait/aScopedUpdateWaitsForOneBufferOnly: ",
            probes.device.name(),
            " finished the trailing buffer before the update returned; "
            "CommandBufferWaitOverlap tells whether that is a failure");
};

auto tScopedUpdateOverlaps =
    test("CommandBufferWaitOverlap/aScopedUpdateWaitsForOneBufferOnly") = []
{
    if (!Device::shared().isValid())
        return;

    constexpr auto trailingPasses = 4;
    constexpr auto maxAttempts = 16;
    constexpr auto routineOverlaps = 6;
    constexpr auto attemptsToSeeAnyOverlap = 4;

    auto probes = ScopedUpdateProbes {};

    // Interleaved, so both probes sample the same moments. A device that
    // signals them together only now and then (Honeykrisp with other processes
    // on the GPU) gives the plain wait an odd overlap the update never got, by
    // chance alone; only a wait that overlaps routinely makes an update that
    // never did a failure.
    auto overlapped = false;
    auto waitOverlaps = 0;
    auto attempt = 0;

    const auto deviceNeverOverlaps = [&]
    { return attempt >= attemptsToSeeAnyOverlap && waitOverlaps == 0; };

    const auto routineOverlapsStillReachable = [&]
    { return waitOverlaps + (maxAttempts - attempt) >= routineOverlaps; };

    const auto worthAnotherAttempt = [&]
    {
        return !overlapped && attempt < maxAttempts && !deviceNeverOverlaps()
               && routineOverlapsStillReachable();
    };

    for (; worthAnotherAttempt(); ++attempt)
    {
        overlapped = probes.updateFoundTrailingStillRunning(trailingPasses);

        if (!overlapped && probes.waitFoundTrailingStillRunning(trailingPasses))
            ++waitOverlaps;
    }

    if (!overlapped && waitOverlaps < routineOverlaps)
    {
        LOG("CommandBufferWaitOverlap/aScopedUpdateWaitsForOneBufferOnly: ",
            probes.device.name(),
            " reported a submission done while a later one ran ",
            waitOverlaps,
            " times in ",
            attempt);
        return;
    }

    check(overlapped);
};
} // namespace CommandBufferWaitTests
