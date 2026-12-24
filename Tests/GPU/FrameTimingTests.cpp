#include "Common.h"

#include <eacp/GPU/Timing/PassShares.h>
#include <eacp/GPU/Timing/TimestampQueries.h>

#include <algorithm>
#include <cmath>
#include <string>

// Device::lastFrameTimings() - what the GPU spent on each labelled pass.
//
// Two halves, tested differently. The bookkeeping half is exact and is what
// most of this file is about: which labels come back, in what order, how many,
// and how far behind the frame being drawn they are. A wrong sample index or a
// slot recycled a frame early shows up there as labels and numbers that do not
// line up, and it shows up the same way on both backends.
//
// The durations themselves are a measurement, so the assertions about them are
// bounds - non-negative, not absurd, the frame at least as long as the passes
// inside it. How overlapping passes are charged is arithmetic, so it is tested
// on synthetic intervals through sharePassTimes, where a loaded GPU cannot move
// the numbers.
//
// Every frame here is an off-screen one through View::renderToImage, so there
// is no window and this runs in CI. Off-screen frames block until the GPU has
// finished, which is also what makes the timing deterministic to read: the
// numbers for a frame are always available by the time the next one begins.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace
{
// A view whose only job is to open the passes it is told to, with the labels it
// is given. Nothing is drawn: a pass with no draws still has a start and an end
// and is still exactly one entry in the timings, which is what is being counted.
struct TimedView final : GPUView
{
    TimedView() { setSampleCount(1); }

    void render(Frame& frame) override
    {
        for (const auto& label: labels)
            auto pass = frame.beginPass({.clearColor = {0.f, 0.4f, 0.f, 1.f},
                                         .clear = true,
                                         .label = label});
    }

    Vector<std::string> labels;
};

const FrameTimings& renderAndCollect(TimedView& view)
{
    // Large enough that every pass's clear outlasts a timestamp tick. NVIDIA's
    // tick is 32 ns, and on an RTX 5070 Ti a clear of a target already cleared
    // this frame takes less than that at 64x64 and about 500 ns at 512x512, so
    // at the smaller size the second pass usually read a span of exactly zero.
    view.setBounds({0.f, 0.f, 512.f, 512.f});

    // Twice: the first frame is the one being measured, and the second is what
    // collects it. Nothing waits for the GPU to make that happen - a frame's
    // numbers are picked up at the start of a later frame, which is the whole
    // design and is why this needs two.
    view.renderToImage(1.f);
    view.renderToImage(1.f);

    return Device::shared().lastFrameTimings();
}

// Per-pass timing needs hardware counters. The frame total does not, so a
// device without them still reports everything except the breakdown - and the
// cases about the breakdown have nothing to say there.
bool canTimePasses()
{
    return Device::shared().isValid() && Device::shared().supportsPassTimings();
}
} // namespace

// The wiring, stated as directly as it can be: the labels a frame gave its
// passes come back, all of them, in the order they were encoded. A sample index
// off by one or a slot read a frame early puts the wrong number against a name
// here, and nothing else in the suite would notice.
auto tLabelsComeBackInOrder = test("FrameTiming/labelsComeBackInOrder") = []
{
    if (!Device::shared().isValid())
        return;

    auto view = TimedView {};
    view.labels = {"first", "second", "third"};

    const auto& timings = renderAndCollect(view);

    if (!canTimePasses())
        return;

    check(timings.passes.size() == 3);
    check(timings.passes[0].label == "first");
    check(timings.passes[1].label == "second");
    check(timings.passes[2].label == "third");
};

// The other half of the contract, and the reason the label is the switch: a
// pass that does not ask to be timed is not timed, and does not appear.
auto tUnlabelledPassesAreNotTimed =
    test("FrameTiming/unlabelledPassesAreNotTimed") = []
{
    if (!Device::shared().isValid())
        return;

    auto view = TimedView {};
    view.labels = {"", "", ""};

    const auto& timings = renderAndCollect(view);

    check(timings.passes.size() == 0);

    // The frame itself is still measured. That number needs no counters and no
    // labels, so it is the one that is always there.
    check(timings.milliseconds >= 0.0);
};

// Mixed, because the ordinals are handed out per timed pass rather than per
// pass: an unlabelled one in the middle must not leave a gap or shift the
// labels that follow it onto the wrong samples.
auto tOnlyLabelledPassesTakeSlots =
    test("FrameTiming/onlyLabelledPassesTakeSlots") = []
{
    if (!Device::shared().isValid())
        return;

    auto view = TimedView {};
    view.labels = {"before", "", "after"};

    const auto& timings = renderAndCollect(view);

    if (!canTimePasses())
        return;

    check(timings.passes.size() == 2);
    check(timings.passes[0].label == "before");
    check(timings.passes[1].label == "after");
};

// The cap is a fixed pool, so a frame past it has to lose the extra passes
// rather than write off the end of the sample buffer. maxTimedPasses back out
// of four more than that is the documented behaviour; a crash or all of them
// is not.
auto tPassesPastTheCapAreDropped =
    test("FrameTiming/passesPastTheCapAreDropped") = []
{
    if (!Device::shared().isValid())
        return;

    auto view = TimedView {};

    for (auto pass = 0; pass < GpuTimestamps::maxTimedPasses + 4; ++pass)
        view.labels.add(Strings::concat("pass", pass));

    const auto& timings = renderAndCollect(view);

    if (!canTimePasses())
        return;

    check(timings.passes.size() == GpuTimestamps::maxTimedPasses);

    // The ones that survived are the first ones, in order - the cap drops the
    // tail rather than an arbitrary handful.
    check(timings.passes[0].label == "pass0");
    check(timings.passes[GpuTimestamps::maxTimedPasses - 1].label
          == Strings::concat("pass", GpuTimestamps::maxTimedPasses - 1));
};

// Timings describe a frame that has already been drawn, and saying which one is
// what makes them usable: a profiler that cannot tell how far behind it is
// cannot tell a stale reading from a fresh one.
auto tTimingsNameAnEarlierFrame = test("FrameTiming/timingsNameAnEarlierFrame") = []
{
    if (!Device::shared().isValid())
        return;

    auto view = TimedView {};
    view.labels = {"only"};

    const auto& timings = renderAndCollect(view);

    // Whether anything comes back at all on a device with no counters is the
    // one place the backends genuinely differ: Metal measures the frame from
    // the command buffer, so it reports one either way, while D3D12 and Vulkan
    // measure it with the same queries as the passes and have nothing without
    // them.
    //
    // Worth stating rather than skipping everywhere, because the Metal half is
    // what caught the bug this case exists for - a slot that could never
    // complete was left pending forever, and four of those stopped the timer
    // for good on exactly the machines that cannot sample counters.
    if constexpr (!Platform::isApple())
        if (!Device::shared().supportsPassTimings())
            return;

    check(timings.frameIndex > 0);
    check(timings.frameIndex < Device::shared().frameIndex());
};

// The durations, held to what can be asserted about a measurement without
// asserting how a GPU schedules work.
auto tDurationsAreBounded = test("FrameTiming/durationsAreBounded") = []
{
    if (!Device::shared().isValid())
        return;

    auto view = TimedView {};
    view.labels = {"one", "two"};

    const auto& timings = renderAndCollect(view);

    check(timings.milliseconds >= 0.0);
    check(timings.milliseconds < 1000.0);

    if (!canTimePasses())
        return;

    auto total = 0.0;

    for (const auto& pass: timings.passes)
    {
        // A pass that ran took *some* time. Zero is what a sample the GPU never
        // wrote reads as, so this is the case that fails if the sample indices
        // are swapped, point at one slot, or never reach the pass descriptor -
        // each of which leaves every other case here passing happily against a
        // column of zeroes.
        check(pass.spanMilliseconds > 0.0);
        check(pass.spanMilliseconds < 1000.0);

        check(pass.milliseconds >= 0.0);
        check(pass.milliseconds <= pass.spanMilliseconds + 1e-6);

        total += pass.milliseconds;
    }

    // The passes run inside the command buffer, so together they cannot outlast
    // it. This is the case that pins the tick-to-milliseconds conversion, and
    // it is worth saying why the slack is this small: the two numbers come from
    // different mechanisms - counter samples against the command buffer's own
    // GPU times - so a scale that is out by a factor puts the passes outside
    // the frame containing them and nothing else here notices.
    //
    // Written loose the first time, it missed exactly that: at 41.667x out, two
    // passes reading 0.19ms each sat inside a frame reading 0.02ms and a
    // one-millisecond tolerance waved it through.
    check(total <= timings.milliseconds + 0.05);
};

namespace FrameTimingTests
{
namespace
{
struct TimingVertex
{
    float position[2];
};
} // namespace
} // namespace FrameTimingTests

EACP_SHADER_VALUE(FrameTimingTests::TimingVertex, Float2)

namespace FrameTimingTests
{
namespace
{
constexpr TimingVertex fullQuad[] = {
    {{-1.f, -1.f}},
    {{1.f, -1.f}},
    {{1.f, 1.f}},
    {{-1.f, -1.f}},
    {{1.f, 1.f}},
    {{-1.f, 1.f}},
};

constexpr auto lightIterations = 1.f;
constexpr auto heavyIterations = 1000.f;

// A fragment shader whose cost is a loop count, so a pass's weight is set by a
// number rather than by how much it draws.
struct LoopShader final : ShaderProgram
{
    LoopShader() { compile(); }

    void define() override
    {
        auto position = vertexInput(&TimingVertex::position);
        auto uv = varying(position);

        setPosition(float4(position, 0.f, 1.f));

        auto total = var(0.f);
        auto i = var(0.f);

        loop(i < iterations,
             [&]
             {
                 total += sin(uv.x() * 13.f + i) * 0.001f;
                 i += 1.f;
             });

        setFragment(float4(total, uv.y(), 0.f, 1.f)
                    + sample(previous, uv * 0.5f + 0.5f) * 0.001f);
    }

    Uniform<Float> iterations;
    Uniform<Texture2D> previous;

    EACP_SHADER(iterations, previous)
};

Texture makeWorkTarget()
{
    auto descriptor = TextureDescriptor {.width = 256,
                                         .height = 256,
                                         .format = TextureFormat::BGRA8Unorm,
                                         .renderTarget = true};
    return Device::shared().makeTexture(descriptor);
}

// Each pass samples what the one before it drew, so each has to wait for it:
// the shape of a frame whose passes feed each other, which is where a pass used
// to be charged for the ones it waited behind. Writing one target is not enough
// - a GPU may shade two clears of the same texture side by side.
struct WorkView final : GPUView
{
    explicit WorkView(std::initializer_list<float> costs)
    {
        setSampleCount(1);

        for (auto cost: costs)
        {
            auto& shader = shaders.createNew();
            shader.iterations = cost;
            shader.setVertices(fullQuad, 6);
            shader.prepare(1);
        }
    }

    void render(Frame& frame) override
    {
        for (auto index = 0; index < shaders.size(); ++index)
        {
            auto& shader = *shaders[index];
            shader.previous = targets[(index + 1) % 2];

            auto pass = frame.beginPass(targets[index % 2],
                                        {.label = Strings::concat("pass", index)});
            pass.draw(shader);
        }
    }

    Texture targets[2] = {makeWorkTarget(), makeWorkTarget()};
    OwnedVector<LoopShader> shaders;
};

} // namespace

// Six real passes, one heavy, each sampling the last: on a tile-based GPU the
// later passes' spans reach back over the heavy one, and the shares must still
// fit inside the frame.
auto tSharesStayInsideTheFrame = test("FrameTiming/sharesStayInsideTheFrame") = []
{
    if (!Device::shared().isValid())
        return;

    constexpr auto passCount = 6;
    constexpr auto frameTolerance = 0.05;

    auto view = WorkView {{lightIterations,
                           lightIterations,
                           heavyIterations,
                           lightIterations,
                           lightIterations,
                           lightIterations}};

    view.setBounds({0.f, 0.f, 64.f, 64.f});
    view.renderToImage(1.f);
    view.renderToImage(1.f);

    const auto& timings = Device::shared().lastFrameTimings();

    if (!canTimePasses())
        return;

    check(timings.passes.size() == passCount);

    auto total = 0.0;

    for (const auto& pass: timings.passes)
    {
        check(pass.milliseconds >= 0.0);
        check(pass.milliseconds <= timings.milliseconds + frameTolerance);
        total += pass.milliseconds;
    }

    check(total <= timings.milliseconds + frameTolerance);
};
} // namespace FrameTimingTests

namespace TimestampQueryTests
{
namespace
{
constexpr auto tolerance = 1e-9;
constexpr auto previousFrameStart = std::uint64_t {8'000};

struct RecordedTicks
{
    void write(int pass, std::uint64_t start, std::uint64_t end)
    {
        ticks[TimestampQueries::passStart(pass)] = start;
        ticks[TimestampQueries::passEnd(pass)] = end;
        passCount = std::max(passCount, pass + 1);
    }

    double resolve(PassActivity* activity, std::uint64_t earliest = 0)
    {
        TimestampQueries::spanFrameOverPasses(ticks, passCount, earliest);
        return TimestampQueries::resolve(ticks, passCount, 1.0, activity);
    }

    std::uint64_t ticks[TimestampQueries::perSlot] = {};
    int passCount = 0;
};
} // namespace

auto tFrameSpansItsPasses = test("TimestampQueries/theFrameSpansItsPasses") = []
{
    auto recorded = RecordedTicks {};
    recorded.write(0, 1'000, 1'400);
    recorded.write(1, 900, 1'100);
    recorded.write(2, 1'500, 1'500);

    PassActivity activity[3] = {};
    check(Maths::nearlyEqual(recorded.resolve(activity), 600.0, tolerance));

    check(activity[0].count == 1);
    check(Maths::nearlyEqual(activity[0].intervals[0].begin, 100.0, tolerance));
    check(Maths::nearlyEqual(activity[0].intervals[0].end, 500.0, tolerance));
    check(activity[1].count == 1);
    check(activity[2].count == 0);
};

auto tBadTicksAreLeftOut =
    test("TimestampQueries/missingOrBackwardTicksAreLeftOut") = []
{
    auto recorded = RecordedTicks {};
    recorded.write(0, 0, 5'000);
    recorded.write(1, 9'000, 0);
    recorded.write(2, 8'000, 7'000);
    recorded.write(3, 1'000, 1'250);

    PassActivity activity[4] = {};
    check(Maths::nearlyEqual(recorded.resolve(activity), 250.0, tolerance));

    check(activity[0].count == 0);
    check(activity[1].count == 0);
    check(activity[2].count == 0);
    check(activity[3].count == 1);
};

auto tNoTicksIsNoTime = test("TimestampQueries/noTicksIsNoTime") = []
{
    auto recorded = RecordedTicks {};
    recorded.write(0, 0, 0);

    PassActivity activity[1] = {};
    check(recorded.resolve(activity) == 0.0);
    check(activity[0].count == 0);
    check(TimestampQueries::wroteNone(recorded.ticks));
};

auto tLongPastTicksAreLeftOut =
    test("TimestampQueries/ticksFromLongBeforeTheFrameAreLeftOut") = []
{
    constexpr auto start = std::uint64_t {900'000'000'000'000};

    auto recorded = RecordedTicks {};
    recorded.write(0, start, start + 1'000);
    recorded.write(1, 1'000, 2'000);

    PassActivity activity[2] = {};
    check(Maths::nearlyEqual(recorded.resolve(activity), 1'000.0, tolerance));
    check(activity[0].count == 1);
    check(activity[1].count == 0);
};

auto tEarlierFramesTicksAreLeftOut =
    test("TimestampQueries/ticksFromBeforeThePreviousFrameAreLeftOut") = []
{
    auto recorded = RecordedTicks {};
    recorded.write(0, 9'000, 9'500);
    recorded.write(1, 4'000, 4'100);

    PassActivity activity[2] = {};
    check(Maths::nearlyEqual(
        recorded.resolve(activity, previousFrameStart), 500.0, tolerance));
    check(activity[0].count == 1);
    check(activity[1].count == 0);
};
} // namespace TimestampQueryTests

namespace PassShareTests
{
namespace
{
constexpr auto maxPasses = 4;
constexpr auto exactTolerance = 1e-9;

struct SharedPassTimes
{
    double shares[maxPasses] = {};
    double spans[maxPasses] = {};
};

SharedPassTimes sharePassTimesOf(const PassActivity* activity, int passCount)
{
    auto result = SharedPassTimes {};
    sharePassTimes(activity, passCount, result.shares, result.spans);
    return result;
}

bool isNear(double actual, double expected)
{
    return Maths::nearlyEqual(actual, expected, exactTolerance);
}
} // namespace

auto tPassesInTurnAreChargedTheirOwnTime =
    test("PassShares/passesInTurnAreChargedTheirOwnTime") = []
{
    PassActivity activity[2] = {};
    activity[0].add(0.0, 2.0);
    activity[1].add(3.0, 7.0);

    const auto times = sharePassTimesOf(activity, 2);

    check(isNear(times.shares[0], 2.0));
    check(isNear(times.shares[1], 4.0));
    check(isNear(times.spans[0], 2.0));
    check(isNear(times.spans[1], 4.0));
};

auto tLightPassesQueuedBehindAHeavyOneAreNotChargedForIt =
    test("PassShares/lightPassesQueuedBehindAHeavyOneAreNotChargedForIt") = []
{
    constexpr auto heavyBegin = 1.0;
    constexpr auto heavyEnd = 11.0;
    constexpr auto lightVertexBegin = 2.0;
    constexpr auto lightVertexEnd = 2.5;
    constexpr auto lightFragmentLength = 0.5;

    PassActivity activity[3] = {};
    activity[0].add(0.0, heavyBegin);
    activity[1].add(heavyBegin, heavyEnd);

    activity[2].add(lightVertexBegin, lightVertexEnd);
    activity[2].add(heavyEnd, heavyEnd + lightFragmentLength);

    const auto times = sharePassTimesOf(activity, 3);
    const auto overlap = lightVertexEnd - lightVertexBegin;

    check(isNear(times.spans[2], heavyEnd + lightFragmentLength - lightVertexBegin));
    check(isNear(times.shares[2], overlap / 2.0 + lightFragmentLength));
    check(isNear(times.shares[1], heavyEnd - heavyBegin - overlap / 2.0));

    const auto total = times.shares[0] + times.shares[1] + times.shares[2];
    check(isNear(total, heavyEnd + lightFragmentLength));
};

auto tAPassOverlappingItselfIsOnePass =
    test("PassShares/aPassOverlappingItselfIsOnePass") = []
{
    PassActivity activity[2] = {};
    activity[0].add(0.0, 4.0);
    activity[0].add(1.0, 3.0);
    activity[1].add(2.0, 6.0);

    const auto times = sharePassTimesOf(activity, 2);

    check(isNear(times.shares[0], 3.0));
    check(isNear(times.shares[1], 3.0));
    check(isNear(times.spans[0], 4.0));
};

auto tAPassWithNoSamplesIsChargedNothing =
    test("PassShares/aPassWithNoSamplesIsChargedNothing") = []
{
    PassActivity activity[2] = {};
    activity[1].add(1.0, 2.0);

    const auto times = sharePassTimesOf(activity, 2);

    check(times.shares[0] == 0.0);
    check(times.spans[0] == 0.0);
    check(isNear(times.shares[1], 1.0));
};
} // namespace PassShareTests
