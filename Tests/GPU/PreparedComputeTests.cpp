#include "Buffers.h"
#include "Common.h"

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace PreparedComputeTests
{
constexpr auto count = 100;
constexpr auto floatBytes = (std::int64_t) sizeof(float);

using Values = Array<float, count>;

struct GainKernel final : ComputeProgram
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

struct CountKernel final : ComputeProgram
{
    CountKernel() { compile(); }

    void define() override { atomicAdd(counters, threadId(), 1u); }

    Uniform<AtomicBuffer> counters;

    EACP_SHADER(counters)
};

struct PaintKernel final : ComputeProgram
{
    PaintKernel() { compile(); }

    void define() override
    {
        auto p = threadPosition();
        write(target, p.x, p.y, float4(toFloat(p.x), 0.f, 0.f, 1.f));
    }

    Uniform<WritableTexture2D> target;

    EACP_SHADER(target)
};

struct GridKernel final : ComputeProgram
{
    static constexpr auto width = 13;
    static constexpr auto height = 9;

    GridKernel() { compile(); }

    void define() override
    {
        auto p = threadPosition();
        write(output, p.y * (unsigned) width + p.x, toFloat(p.x + p.y * 100u));
    }

    Uniform<OutputBuffer> output;

    EACP_SHADER(output)
};

Values ramp(float first = 1.f)
{
    auto values = Values {};

    for (auto i = 0; i < count; ++i)
        values[i] = first + (float) i;

    return values;
}

Values scaled(Values values, float gain)
{
    for (auto& value: values)
        value *= gain;

    return values;
}

Values valuesIn(const Buffer& buffer)
{
    auto values = Values {};
    buffer.read(values.data(), sizeof(Values));
    return values;
}

Values valuesIn(Span<const std::uint8_t> bytes)
{
    auto values = Values {};

    check(bytes.getSize() == sizeof(Values));

    if (bytes.getSize() == sizeof(Values))
        std::memcpy(values.data(), bytes.data(), sizeof(Values));

    return values;
}

void writeTo(Span<std::uint8_t> bytes, const Values& values)
{
    check(bytes.getSize() == sizeof(Values));

    if (bytes.getSize() == sizeof(Values))
        std::memcpy(bytes.data(), values.data(), sizeof(Values));
}

Buffer makeValues(const Values& values = {})
{
    return Device::shared().makeBuffer(
        values.data(), sizeof(Values), BufferUsage::Storage);
}

bool canPrepare()
{
    return PreparedCompute::isSupported(Device::shared());
}

struct Gain
{
    Gain()
    {
        kernel.input = source;
        kernel.output = destination;
        kernel.gain = 3.f;
        kernel.prepare();
    }

    void submitAndWait(PreparedCompute& prepared)
    {
        check(prepared.submit());
        prepared.wait();
        check(prepared.isComplete());
        check(!prepared.failed());
    }

    Buffer source = makeValues(ramp());
    Buffer destination = makeValues();
    GainKernel kernel;
};

auto tMatchesOrdinaryDispatch =
    test("PreparedCompute/matchesTheOrdinaryDispatch") = []
{
    if (!canPrepare())
        return;

    auto gain = Gain {};
    auto prepared = PreparedCompute {Device::shared(), gain.kernel, count};
    check(prepared.isValid());
    check(prepared.isComplete());
    check(!prepared.failed());

    gain.submitAndWait(prepared);

    auto ordinary = makeValues();
    gain.kernel.output = ordinary;
    auto commands = Device::shared().makeCommandBuffer();

    {
        auto pass = commands.beginCompute();
        pass.dispatch(gain.kernel, count);
    }

    commands.commit();

    check(valuesIn(gain.destination) == valuesIn(ordinary));
    check(valuesIn(ordinary) == scaled(ramp(), 3.f));
};

auto tReadsUniformsEachTime =
    test("PreparedCompute/readsUniformsAtEverySubmission") = []
{
    if (!canPrepare())
        return;

    auto gain = Gain {};
    auto prepared = PreparedCompute {Device::shared(), gain.kernel, count};

    for (auto value: {2.f, 5.f, -1.f})
    {
        gain.kernel.gain = value;
        gain.submitAndWait(prepared);
        check(valuesIn(gain.destination) == scaled(ramp(), value));
    }
};

auto tKeepsItsBuffers = test("PreparedCompute/keepsTheBuffersItCaptured") = []
{
    if (!canPrepare())
        return;

    auto gain = Gain {};
    auto prepared = PreparedCompute {Device::shared(), gain.kernel, count};

    auto otherSource = makeValues(ramp(500.f));
    auto otherDestination = makeValues();
    gain.kernel.input = otherSource;
    gain.kernel.output = otherDestination;

    gain.submitAndWait(prepared);

    check(valuesIn(gain.destination) == scaled(ramp(), 3.f));
    check(valuesIn(otherDestination) == Values {});
};

auto tOutlivesItsBuffers = test("PreparedCompute/outlivesTheBuffersItCaptured") = []
{
    if (!canPrepare())
        return;

    auto kernel = GainKernel {};
    auto source = std::make_optional(makeValues());
    auto destination = std::make_optional(makeValues());
    kernel.input = *source;
    kernel.output = *destination;
    kernel.gain = 2.f;
    kernel.prepare();

    auto prepared = PreparedCompute {Device::shared(), kernel, count};
    source.reset();
    destination.reset();

    writeTo(prepared.inputBytes(kernel.input), ramp());
    check(prepared.submit());
    prepared.wait();
    check(valuesIn(prepared.outputBytes(kernel.output)) == scaled(ramp(), 2.f));
};

auto tRoundTripsThroughSpans = test("PreparedCompute/roundTripsThroughItsSpans") = []
{
    if (!canPrepare())
        return;

    auto gain = Gain {};
    auto prepared = PreparedCompute {Device::shared(), gain.kernel, count};

    for (auto block = 0; block < 4; ++block)
    {
        const auto values = ramp((float) block * 10.f);
        writeTo(prepared.inputBytes(gain.kernel.input), values);
        gain.submitAndWait(prepared);
        check(valuesIn(prepared.outputBytes(gain.kernel.output))
              == scaled(values, 3.f));
    }

    check(prepared.inputBytes(gain.kernel.output).empty());
    check(prepared.outputBytes(gain.kernel.input).empty());

    auto stranger = GainKernel {};
    check(prepared.inputBytes(stranger.input).empty());
};

auto tSpansHonourRanges = test("PreparedCompute/spansHonourABufferRange") = []
{
    if (!canPrepare())
        return;

    auto& device = Device::shared();
    const auto offset = (std::int64_t) device.storageBufferOffsetAlignment() * 4;
    const auto wholeBytes = offset + (std::int64_t) sizeof(Values);

    auto source = device.makeBuffer(wholeBytes, BufferUsage::Storage);
    auto destination = device.makeBuffer(wholeBytes, BufferUsage::Storage);

    const auto marker = -7.f;
    destination.update(&marker, floatBytes);

    auto kernel = GainKernel {};
    kernel.input = BufferRange {&source, offset, sizeof(Values)};
    kernel.output = BufferRange {&destination, offset, wholeBytes};
    kernel.gain = 4.f;
    kernel.prepare();

    auto prepared = PreparedCompute {device, kernel, count};
    writeTo(prepared.inputBytes(kernel.input), ramp());
    check(prepared.submit());
    prepared.wait();

    const auto expected = scaled(ramp(), 4.f);
    check(valuesIn(prepared.outputBytes(kernel.output)) == expected);

    auto written = Values {};
    destination.read(written.data(), sizeof(Values), offset);
    check(written == expected);

    auto before = 0.f;
    destination.read(&before, floatBytes);
    check(before == marker);
};

auto tDispatchesGrids = test("PreparedCompute/dispatchesATwoDimensionalKernel") = []
{
    if (!canPrepare())
        return;

    constexpr auto cells = GridKernel::width * GridKernel::height;

    auto& device = Device::shared();
    auto destination = device.makeBuffer(cells * floatBytes, BufferUsage::Storage);

    auto kernel = GridKernel {};
    kernel.output = destination;
    kernel.prepare();

    auto prepared =
        PreparedCompute {device, kernel, GridKernel::width, GridKernel::height};
    check(prepared.submit());
    prepared.wait();

    float values[cells] = {};
    destination.read(values, sizeof(values));

    for (auto y = 0; y < GridKernel::height; ++y)
        for (auto x = 0; x < GridKernel::width; ++x)
            check(values[y * GridKernel::width + x] == (float) (x + y * 100));

    check(!PreparedCompute {device, kernel, cells}.isValid());
};

auto tRefusesTextures = test("PreparedCompute/refusesAKernelThatBindsATexture") = []
{
    if (!canPrepare())
        return;

    auto descriptor = TextureDescriptor {};
    descriptor.width = 8;
    descriptor.height = 8;
    descriptor.computeWrite = true;

    auto& device = Device::shared();
    auto texture = device.makeTexture(descriptor);
    auto kernel = PaintKernel {};
    kernel.target = texture;
    kernel.prepare();
    check(kernel.isValid());

    auto prepared = PreparedCompute {device, kernel, 8, 8};
    check(!prepared.isValid());
    check(!prepared.submit());
    check(prepared.isComplete());
    check(!prepared.failed());
    prepared.wait();
};

auto tRefusesUnready = test("PreparedCompute/refusesWhatItCannotSubmit") = []
{
    if (!canPrepare())
        return;

    auto& device = Device::shared();
    auto buffer = makeValues();

    auto unprepared = GainKernel {};
    unprepared.input = buffer;
    unprepared.output = buffer;
    auto prepared = PreparedCompute {device, unprepared, count};
    check(!prepared.isValid());
    check(prepared.inputBytes(unprepared.input).empty());

    auto unassigned = GainKernel {};
    unassigned.input = buffer;
    unassigned.prepare();
    check(!PreparedCompute {device, unassigned, count}.isValid());

    auto gain = Gain {};
    check(!PreparedCompute {device, gain.kernel, 0}.isValid());
};

auto tRefusesUnsupported =
    test("PreparedCompute/isInvalidWhereItIsNotSupported") = []
{
    auto& device = Device::shared();

    if (!device.isValid() || canPrepare())
        return;

    auto gain = Gain {};
    auto prepared = PreparedCompute {device, gain.kernel, count};
    check(!prepared.isValid());
    check(!prepared.submit());
    check(prepared.isComplete());
};

auto tDestroysInFlight = test("PreparedCompute/canBeDestroyedInFlight") = []
{
    if (!canPrepare())
        return;

    for (auto round = 0; round < 50; ++round)
    {
        auto gain = Gain {};
        gain.kernel.gain = (float) round;

        {
            auto prepared = PreparedCompute {Device::shared(), gain.kernel, count};
            check(prepared.submit());
        }

        check(valuesIn(gain.destination) == scaled(ramp(), (float) round));
    }
};

auto tOneSubmissionAtATime =
    test("PreparedCompute/refusesToSubmitWhileInFlight") = []
{
    if (!canPrepare())
        return;

    constexpr auto threads = 1 << 20;
    constexpr auto wantedRefusals = 20;
    constexpr auto maxAttempts = 100'000;

    auto& device = Device::shared();
    auto zeros = Vector<std::uint32_t> {};
    zeros.resize(threads);
    auto counters =
        device.makeBuffer(zeros.data(),
                          (std::int64_t) threads * (int) sizeof(std::uint32_t),
                          BufferUsage::Storage);

    auto kernel = CountKernel {};
    kernel.counters = counters;
    kernel.prepare();

    auto prepared = PreparedCompute {device, kernel, threads};
    auto accepted = 0;
    auto refused = 0;

    for (auto i = 0; i < maxAttempts && refused < wantedRefusals; ++i)
    {
        const auto wasComplete = prepared.isComplete();
        const auto submitted = prepared.submit();

        // Only the GPU finishing between the two calls makes them differ.
        check(submitted || !wasComplete);
        if (submitted)
            ++accepted;
        else
            ++refused;
    }

    prepared.wait();
    check(accepted > 0);
    check(refused > 0);

    // A submission that got past one in flight or a refusal that ran would
    // both show here.
    auto last = std::uint32_t {};
    std::memcpy(&last, prepared.outputBytes(kernel.counters).data(), sizeof(last));
    check(last == (std::uint32_t) accepted);
};

auto tRunsOnAWorkerThread = test("PreparedCompute/runsOnAWorkersOwnDevice") = []
{
    if (!Platform::hasThreads() || !canPrepare())
        return;

    constexpr auto blocks = 16;
    auto correctBlocks = 0;

    auto worker = Threads::Thread(
        [&]
        {
            auto device = Device();
            auto source = device.makeBuffer(sizeof(Values), BufferUsage::Storage);
            auto destination =
                device.makeBuffer(sizeof(Values), BufferUsage::Storage);

            auto kernel = GainKernel {};
            kernel.input = source;
            kernel.output = destination;
            kernel.prepare(device);

            auto prepared = PreparedCompute {device, kernel, count};

            for (auto block = 0; block < blocks && prepared.isValid(); ++block)
            {
                const auto values = ramp((float) block * 10.f);
                const auto gain = (float) (block + 2);

                writeTo(prepared.inputBytes(kernel.input), values);
                kernel.gain = gain;

                if (!prepared.submit())
                    return;

                prepared.wait();

                if (!prepared.failed()
                    && valuesIn(prepared.outputBytes(kernel.output))
                           == scaled(values, gain))
                    ++correctBlocks;
            }
        });

    worker.join();
    check(correctBlocks == blocks);
};
} // namespace PreparedComputeTests
