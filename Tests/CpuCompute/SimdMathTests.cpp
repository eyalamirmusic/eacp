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
    Log10,
    Tangent,
    Arctangent,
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
    store(Log10, log10(x));
    store(Tangent, tan(x));
    store(Arctangent, atan(x));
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
        case Log10:
            return std::log10(x);
        case Tangent:
            return std::tan(x);
        case Arctangent:
            return std::atan(x);
        default:
            return std::tanh(x);
    }
}

using RowFunction = void (*)(Word*, const Word*, int);

constexpr auto rowFunctions = std::array<RowFunction, 10> {SimdMath::sin,
                                                           SimdMath::cos,
                                                           SimdMath::tan,
                                                           SimdMath::atan,
                                                           SimdMath::tanh,
                                                           SimdMath::exp,
                                                           SimdMath::exp2,
                                                           SimdMath::log,
                                                           SimdMath::log2,
                                                           SimdMath::log10};

using RowPairFunction = void (*)(Word*, const Word*, const Word*, int);

constexpr auto rowPairFunctions =
    std::array<RowPairFunction, 2> {SimdMath::pow, SimdMath::atan2};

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

constexpr auto halfPi = 0x1.921fb6p0f;
constexpr auto vectorWidth = 4;
constexpr auto untouched = -7.f;

struct BoundedFunction
{
    using Shade = Float4 (*)(const Float4&, const Float4&);
    using Exact = double (*)(double, double);

    std::string_view name;
    Shade shade;
    Exact exact;
    double ulps;
};

const auto boundedFunctions = std::array<BoundedFunction, 5> {
    BoundedFunction {"log10",
                     [](const Float4& a, const Float4&) { return log10(a); },
                     [](double a, double) { return std::log10(a); },
                     0.52},
    BoundedFunction {"tan",
                     [](const Float4& a, const Float4&) { return tan(a); },
                     [](double a, double) { return std::tan(a); },
                     2.0},
    BoundedFunction {"atan",
                     [](const Float4& a, const Float4&) { return atan(a); },
                     [](double a, double) { return std::atan(a); },
                     1.5},
    BoundedFunction {"pow",
                     [](const Float4& a, const Float4& b) { return pow(a, b); },
                     [](double a, double b) { return std::pow(a, b); },
                     0.55},
    BoundedFunction {"atan2",
                     [](const Float4& a, const Float4& b) { return atan2(a, b); },
                     [](double a, double b) { return std::atan2(a, b); },
                     1.8}};

// Threads whose id is a multiple of three leave their record untouched.
struct MaskedVectorKernel final : ComputeKernel
{
    explicit MaskedVectorKernel(BoundedFunction::Shade shadeToUse)
        : shade(shadeToUse)
    {
        compile();
    }

    void define() override
    {
        auto i = threadId();
        auto a = left.read4(i);
        auto b = right.read4(i);
        auto result =
            var(float4(constant(untouched), untouched, untouched, untouched));

        ifThen(i % 3u != 0u, [&] { result = shade(a, b); });
        write(output, i, result.get());
    }

    BoundedFunction::Shade shade;
    Uniform<InputBuffer> left;
    Uniform<InputBuffer> right;
    Uniform<OutputBuffer> output;
    EACP_SHADER(left, right, output)
};

struct ScalarOperandKernel final : ComputeKernel
{
    ScalarOperandKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i * 2u, pow(input.read4(i), scalar));
        write(output, i * 2u + 1u, atan2(input.read4(i), scalar));
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;
    Uniform<Float> scalar;
    EACP_SHADER(input, output, scalar)
};

struct OperandPairs
{
    void add(float a, float b)
    {
        left.add(a);
        right.add(b);
    }

    void padToWholeVectors()
    {
        while (left.size() % vectorWidth != 0)
            add(1.f, 1.f);
    }

    Vector<float> left;
    Vector<float> right;
};

bool isWithin(float result, double exact, double ulps)
{
    if (std::isnan(exact))
        return std::isnan(result);

    if (std::fabs(exact) < FLT_MIN)
        return sameBits(result, std::copysign(0.f, (float) exact));

    if (std::fabs(exact) > FLT_MAX)
        return sameBits(result, std::copysign(INFINITY, (float) exact));

    return ulpsFromExact(result, exact) <= ulps;
}

void checkMaskedVectors(const BoundedFunction& function, const OperandPairs& pairs)
{
    auto kernel = MaskedVectorKernel {function.shade};
    auto executor = Executor {kernel};
    check(executor.isValid(), executor.reason());

    auto output = makeFloats(pairs.left.size(), 0.f);
    auto bindings = Bindings {};
    bindings.set(kernel.left, pairs.left);
    bindings.set(kernel.right, pairs.right);
    bindings.set(kernel.output, output);
    check(executor.dispatch(bindings, output.size() / vectorWidth));

    for (auto i = 0; i < output.size(); ++i)
    {
        if (i / vectorWidth % 3 == 0)
        {
            check(output[i] == untouched);
            continue;
        }

        auto a = pairs.left[i];
        auto b = pairs.right[i];
        check(isWithin(output[i], function.exact(a, b), function.ulps),
              Strings::format("{}({}, {}) is {}", function.name, a, b, output[i]));
    }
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
    check(above[Log10] == INFINITY);
    check(std::isnan(above[Tangent]));
    check(ulpsBetween(above[Arctangent], halfPi) <= 1);

    auto below = evaluatedAt(-INFINITY);
    check(std::isnan(below[Sine]));
    check(std::isnan(below[Cosine]));
    check(below[Tanh] == -1.f);
    check(below[SaturatingTanh] == -1.f);
    check(sameBits(below[Exp], 0.f));
    check(sameBits(below[Exp2], 0.f));
    check(std::isnan(below[Log]));
    check(std::isnan(below[Log2]));
    check(std::isnan(below[Log10]));
    check(std::isnan(below[Tangent]));
    check(ulpsBetween(below[Arctangent], -halfPi) <= 1);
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
        check(results[Log10] == -INFINITY);
        check(sameBits(results[Tangent], zero));
        check(sameBits(results[Arctangent], zero));
    }
};

auto tSimdMathLog = test("SimdMath/logOfANegativeIsNanAndOfASubnormalFinite") = []
{
    for (auto negative: {-1.f, -FLT_MIN, -FLT_MAX})
    {
        auto results = evaluatedAt(negative);
        check(std::isnan(results[Log]));
        check(std::isnan(results[Log2]));
        check(std::isnan(results[Log10]));
    }

    auto smallest = evaluatedAt(FLT_TRUE_MIN);
    check(smallest[Log2] == -149.f);
    check(ulpsBetween(smallest[Log], std::log(FLT_TRUE_MIN))
          <= transcendentalToleranceUlps);
    check(ulpsBetween(smallest[Log10], std::log10(FLT_TRUE_MIN))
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
        check(results[Tangent] == 0.f);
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

auto tSimdMathMaskedVectors =
    test("SimdMath/vectorsUnderAMaskAreWithinTheirBounds") = []
{
    auto pairs = OperandPairs {};

    for (auto step = 1; step <= 6000; ++step)
    {
        auto a = (float) step * 0.00431f;
        auto b = (float) (step * 7 % 601 - 300) * 0.0317f;
        pairs.add(a, b);
        pairs.add(-a, b);
        pairs.add(a * 1000.f, b);
        pairs.add(a, (float) (step % 21 - 10));
        pairs.add(-a, (float) (step % 21 - 10));
    }

    pairs.padToWholeVectors();

    for (const auto& function: boundedFunctions)
        checkMaskedVectors(function, pairs);
};

auto tSimdMathSpecialPairs = test("SimdMath/specialValuesInVectorsMatchStd") = []
{
    auto specials = std::array {
        0.f, -0.f, 1.f, -1.f, 10.f, 2.5f, -3.f, 4.f, INFINITY, -INFINITY, NAN};

    constexpr auto elementsPerMaskPeriod = 3 * vectorWidth;
    auto pairs = OperandPairs {};

    for (auto a: specials)
        for (auto b: specials)
            for (auto element = 0; element < elementsPerMaskPeriod; ++element)
                pairs.add(a, b);

    for (const auto& function: boundedFunctions)
        checkMaskedVectors(function, pairs);
};

auto tSimdMathPowUnderflow = test("SimdMath/powFlushesASubnormalResultToZero") = []
{
    auto results = std::array<Word, 4> {};
    auto bases = std::array {
        bitsOf(2.f), bitsOf(-2.f), bitsOf(FLT_TRUE_MIN), bitsOf(FLT_MIN)};
    auto exponents =
        std::array {bitsOf(-130.f), bitsOf(-131.f), bitsOf(1.f), bitsOf(1.f)};
    SimdMath::pow(results.data(), bases.data(), exponents.data(), 4);

    check(results[0] == bitsOf(0.f));
    check(results[1] == bitsOf(-0.f));
    check(results[2] == bitsOf(0.f));
    check(results[3] == bitsOf(FLT_MIN));
};

auto tSimdMathScalarOperand =
    test("SimdMath/aUniformOperandGivesTheBitsOfAVectorOne") = []
{
    auto kernel = ScalarOperandKernel {};
    auto executor = Executor {kernel};
    check(executor.isValid(), executor.reason());

    auto input = ordinaryAndEdgeInputs();

    while (input.size() % vectorWidth != 0)
        input.add(1.f);

    auto count = input.size();
    auto bases = bitsOf(input);
    auto output = makeFloats(count * 2, untouched);
    auto bindings = Bindings {};
    bindings.set(kernel.input, input);
    bindings.set(kernel.output, output);

    for (auto scalar: {0.f, -1.f, 0.5f, 2.2f, -3.f})
    {
        kernel.scalar = scalar;
        check(executor.dispatch(bindings, count / vectorWidth));

        auto scalars = makeUInts(count, bitsOf(scalar));
        auto powers = makeUInts(count, 0u);
        auto angles = makeUInts(count, 0u);
        SimdMath::pow(powers.data(), bases.data(), scalars.data(), count);
        SimdMath::atan2(angles.data(), bases.data(), scalars.data(), count);

        for (auto i = 0; i < count; ++i)
        {
            auto record = i / vectorWidth * 2 * vectorWidth + i % vectorWidth;
            check(bitsOf(output[record]) == powers[i]);
            check(bitsOf(output[record + vectorWidth]) == angles[i]);
        }
    }
};

auto tSimdMathPairPositions =
    test("SimdMath/theLaneAndTheCountChangeNoBitOfAPair") = []
{
    auto left = bitsOf(ordinaryAndEdgeInputs());
    auto right = left;

    for (auto i = 0; i < right.size(); ++i)
        right[i] = left[(i * 37 + 11) % left.size()];

    for (auto function: rowPairFunctions)
    {
        auto alone = makeUInts(left.size(), 0u);

        for (auto i = 0; i < left.size(); ++i)
            function(&alone[i], &left[i], &right[i], 1);

        for (auto count = 1; count <= 70; ++count)
        {
            auto row = makeUInts(count + 1, 0xdeadbeefu);

            for (auto first = 0; first + count <= left.size(); first += count)
            {
                function(
                    row.data(), left.data() + first, right.data() + first, count);

                for (auto lane = 0; lane < count; ++lane)
                    check(row[lane] == alone[first + lane]);

                check(row[count] == 0xdeadbeefu);
            }
        }

        auto overLeft = left;
        function(overLeft.data(), overLeft.data(), right.data(), left.size());
        check(sameWords(overLeft, alone));

        auto overRight = right;
        function(overRight.data(), left.data(), overRight.data(), left.size());
        check(sameWords(overRight, alone));
    }
};
} // namespace SimdMathTests
