#include "Common.h"

#include <eacp/GPU/CpuCompute/SimdMath.h>

#include <NanoTest/NanoTest.h>

#include <array>
#include <cfloat>
#include <cmath>
#include <cstdint>

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;
using namespace eacp::GPU::CpuCompute;
using namespace CpuComputeTests;

namespace SimdMathTests
{
namespace
{
enum Function
{
    Sine,
    Cosine,
    Tanh,
    Exp,
    Exp2,
    Log,
    Log2,
    SaturatingTanh,
    functionCount
};

template <typename Value, typename Store>
void evaluateEach(const Value& x, Store&& store)
{
    store(Sine, sin(x));
    store(Cosine, cos(x));
    store(Tanh, tanh(x));
    store(Exp, exp(x));
    store(Exp2, exp2(x));
    store(Log, log(x));
    store(Log2, log2(x));
    store(SaturatingTanh, saturatingTanh(x));
}

struct PerLaneKernel final : ComputeKernel
{
    PerLaneKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto store = [&](Function function, const Float& value)
        {
            write(output, i * (unsigned) functionCount + (unsigned) function, value);
        };

        evaluateEach(input[i], store);
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;
    EACP_SHADER(input, output)
};

struct PerDispatchKernel final : ComputeKernel
{
    PerDispatchKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto store = [&](Function function, const Float& value)
        {
            write(output, i * (unsigned) functionCount + (unsigned) function, value);
        };

        evaluateEach(argument, store);
    }

    Uniform<OutputBuffer> output;
    Uniform<Float> argument;
    EACP_SHADER(output, argument)
};

Vector<float> evaluated(const Vector<float>& input, PlanOptions options = {})
{
    auto kernel = PerLaneKernel {};
    auto executor = Executor {kernel, options};
    check(executor.isValid());

    auto output = makeFloats(input.size() * functionCount, -7.f);
    auto bindings = Bindings {};
    bindings.set(kernel.input, input);
    bindings.set(kernel.output, output);
    check(executor.dispatch(bindings, input.size()));
    return output;
}

using Results = std::array<float, functionCount>;

Results evaluatedAt(float x)
{
    auto input = makeFloats(1, x);
    auto output = evaluated(input);
    auto results = Results {};

    for (auto function = 0; function < functionCount; ++function)
        results[(std::size_t) function] = output[function];

    return results;
}

Vector<float> ordinaryAndEdgeInputs()
{
    auto values = Vector<float> {};

    for (auto step = -700; step <= 700; ++step)
        values.add((float) step * 0.171f);

    for (auto edge: {0.f,
                     -0.f,
                     1.f,
                     -1.f,
                     FLT_MIN,
                     FLT_TRUE_MIN,
                     -FLT_TRUE_MIN,
                     FLT_MAX,
                     -FLT_MAX,
                     65536.f,
                     1e5f,
                     0x1p23f,
                     INFINITY,
                     -INFINITY,
                     NAN})
        values.add(edge);

    return values;
}

float referenceOf(int function, float x)
{
    switch (function)
    {
        case Exp:
            return std::exp(x);
        case Exp2:
            return std::exp2(x);
        case Log:
            return std::log(x);
        case Log2:
            return std::log2(x);
        default:
            return std::tanh(x);
    }
}

using RowFunction = void (*)(Word*, const Word*, int);

constexpr auto rowFunctions = std::array<RowFunction, 7> {SimdMath::sin,
                                                          SimdMath::cos,
                                                          SimdMath::tanh,
                                                          SimdMath::exp,
                                                          SimdMath::exp2,
                                                          SimdMath::log,
                                                          SimdMath::log2};

Vector<float> multiplesEitherSideOfZero(float spacing)
{
    auto values = Vector<float> {};

    for (auto step = 1; step <= 20000; ++step)
    {
        values.add((float) step * spacing);
        values.add((float) step * -spacing);
    }

    return values;
}

double ulpsFromExact(float result, double exact)
{
    constexpr auto mantissaBits = 23;
    auto ulp = std::ldexp(1.0, std::ilogb(exact) - mantissaBits);
    return std::fabs((double) result - exact) / ulp;
}
} // namespace

auto tSimdMathSine = test("SimdMath/sineAndCosineAreWithinTheirBounds") = []
{
    constexpr auto sineUlps = 3.7;
    constexpr auto sineErrorBesideMultiplesOfPi = 1e-9;
    constexpr auto cosineUlpsAboveHalf = 2.9;

    for (auto spacing: {0.00431f, 3.2767f})
    {
        auto input = multiplesEitherSideOfZero(spacing);
        auto output = evaluated(input);

        for (auto i = 0; i < input.size(); ++i)
        {
            auto x = (double) input[i];
            auto sine = output[i * functionCount + Sine];
            auto cosine = output[i * functionCount + Cosine];
            auto exactSine = std::sin(x);
            auto exactCosine = std::cos(x);

            check(std::fabs(sine - exactSine) <= sineErrorBesideMultiplesOfPi
                  || ulpsFromExact(sine, exactSine) <= sineUlps);
            check(std::fabs(cosine - exactCosine) <= sineErrorBound(x));
            check(std::fabs(exactCosine) <= 0.5
                  || ulpsFromExact(cosine, exactCosine) <= cosineUlpsAboveHalf);
        }
    }
};

auto tSimdMathReference =
    test("SimdMath/everyOtherFunctionIsWithinAFewUlpsOfStd") = []
{
    auto input = multiplesEitherSideOfZero(0.00431f);
    auto output = evaluated(input);

    for (auto function = (int) Tanh; function < functionCount; ++function)
    {
        auto worst = std::int64_t {0};

        for (auto i = 0; i < input.size(); ++i)
            worst = std::max(worst,
                             ulpsBetween(output[i * functionCount + function],
                                         referenceOf(function, input[i])));

        check(worst <= transcendentalToleranceUlps,
              Strings::format("function {} is {} ulps off", function, worst));
    }
};

auto tSimdMathNan = test("SimdMath/aNanStaysANan") = []
{
    for (auto result: evaluatedAt(NAN))
        check(std::isnan(result));
};

auto tSimdMathInfinity = test("SimdMath/infinitiesReachTheirLimits") = []
{
    auto above = evaluatedAt(INFINITY);
    check(std::isnan(above[Sine]));
    check(std::isnan(above[Cosine]));
    check(above[Tanh] == 1.f);
    check(above[SaturatingTanh] == 1.f);
    check(above[Exp] == INFINITY);
    check(above[Exp2] == INFINITY);
    check(above[Log] == INFINITY);
    check(above[Log2] == INFINITY);

    auto below = evaluatedAt(-INFINITY);
    check(std::isnan(below[Sine]));
    check(std::isnan(below[Cosine]));
    check(below[Tanh] == -1.f);
    check(below[SaturatingTanh] == -1.f);
    check(sameBits(below[Exp], 0.f));
    check(sameBits(below[Exp2], 0.f));
    check(std::isnan(below[Log]));
    check(std::isnan(below[Log2]));
};

auto tSimdMathZero = test("SimdMath/zeroIsExactAndKeepsItsSign") = []
{
    for (auto zero: {0.f, -0.f})
    {
        auto results = evaluatedAt(zero);
        check(sameBits(results[Sine], zero));
        check(results[Cosine] == 1.f);
        check(sameBits(results[Tanh], zero));
        check(sameBits(results[SaturatingTanh], zero));
        check(results[Exp] == 1.f);
        check(results[Exp2] == 1.f);
        check(results[Log] == -INFINITY);
        check(results[Log2] == -INFINITY);
    }
};

auto tSimdMathLog = test("SimdMath/logOfANegativeIsNanAndOfASubnormalFinite") = []
{
    for (auto negative: {-1.f, -FLT_MIN, -FLT_MAX})
    {
        auto results = evaluatedAt(negative);
        check(std::isnan(results[Log]));
        check(std::isnan(results[Log2]));
    }

    auto smallest = evaluatedAt(FLT_TRUE_MIN);
    check(smallest[Log2] == -149.f);
    check(ulpsBetween(smallest[Log], std::log(FLT_TRUE_MIN))
          <= transcendentalToleranceUlps);
};

auto tSimdMathExp = test("SimdMath/expOverflowsToInfinityAndUnderflowsToZero") = []
{
    check(std::isfinite(evaluatedAt(88.7f)[Exp]));
    check(evaluatedAt(88.8f)[Exp] == INFINITY);
    check(evaluatedAt(127.f)[Exp2] == 0x1p127f);
    check(evaluatedAt(128.f)[Exp2] == INFINITY);

    check(evaluatedAt(-87.3f)[Exp] >= FLT_MIN);
    check(sameBits(evaluatedAt(-87.4f)[Exp], 0.f));
    check(evaluatedAt(-126.f)[Exp2] == FLT_MIN);
    check(sameBits(evaluatedAt(-126.5f)[Exp2], 0.f));
};

auto tSimdMathLargeAngles = test("SimdMath/largeAnglesLoseAccuracyThenStop") = []
{
    for (auto x: {65535.5f, 65536.f, -65536.f, 1e5f, -2e5f, 1e6f, -4e6f})
    {
        auto results = evaluatedAt(x);
        auto tolerance = sineErrorBound(x);
        check(std::fabs((double) results[Sine] - std::sin((double) x)) <= tolerance);
        check(std::fabs((double) results[Cosine] - std::cos((double) x))
              <= tolerance);
        check(std::fabs(results[Sine]) <= 1.f);
        check(std::fabs(results[Cosine]) <= 1.f);
    }

    for (auto x: {0x1p23f, -0x1p23f, 1e30f, FLT_MAX})
    {
        auto results = evaluatedAt(x);
        check(results[Sine] == 0.f);
        check(results[Cosine] == 1.f);
    }
};

auto tSimdMathUniform = test("SimdMath/aUniformArgumentGivesTheLanesBits") = []
{
    auto kernel = PerDispatchKernel {};
    auto executor = Executor {kernel};
    check(executor.isValid());

    auto input = ordinaryAndEdgeInputs();
    auto perLane = evaluated(input);
    auto output = makeFloats(functionCount * 3, -7.f);
    auto bindings = Bindings {};
    bindings.set(kernel.output, output);

    for (auto i = 0; i < input.size(); ++i)
    {
        kernel.argument = input[i];
        check(executor.dispatch(bindings, 3));

        for (auto at = 0; at < output.size(); ++at)
            check(sameBits(output[at],
                           perLane[i * functionCount + at % functionCount]));
    }
};

auto tSimdMathBatches = test("SimdMath/theBatchWidthChangesNoBit") = []
{
    auto input = ordinaryAndEdgeInputs();
    auto wide = bitsOf(evaluated(input));

    for (auto lanes: {1, 64, 128, 192, 512, 4096})
    {
        auto options = PlanOptions {};
        options.targetBatchLanes = lanes;
        check(sameWords(bitsOf(evaluated(input, options)), wide));
    }
};

auto tSimdMathPositions = test("SimdMath/theLaneAndTheCountChangeNoBit") = []
{
    auto input = bitsOf(ordinaryAndEdgeInputs());

    for (auto function: rowFunctions)
    {
        auto alone = makeUInts(input.size(), 0u);

        for (auto i = 0; i < input.size(); ++i)
            function(&alone[i], &input[i], 1);

        for (auto count = 1; count <= 70; ++count)
        {
            for (auto first = 0; first + count <= input.size(); first += count)
            {
                auto row = makeUInts(count + 1, 0xdeadbeefu);
                function(row.data(), input.data() + first, count);

                for (auto lane = 0; lane < count; ++lane)
                    check(row[lane] == alone[first + lane]);

                check(row[count] == 0xdeadbeefu);
            }
        }

        auto inPlace = input;
        function(inPlace.data(), inPlace.data(), inPlace.size());
        check(sameWords(inPlace, alone));
    }
};
} // namespace SimdMathTests
