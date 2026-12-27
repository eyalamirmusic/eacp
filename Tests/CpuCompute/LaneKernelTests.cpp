#include "Common.h"

#include <eacp/GPU/CpuCompute/Lanes.h>

#include <ESIMD/KernelTiers.h>
#include <NanoTest/NanoTest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <limits>

using namespace nano;
using namespace eacp;
using namespace eacp::GPU::CpuCompute;
using namespace CpuComputeTests;

// Every row of every instruction set this CPU runs, against the operation written
// out for one lane.
namespace LaneKernelTests
{
namespace
{
constexpr auto infinity = std::numeric_limits<float>::infinity();
constexpr auto guardWord = 0xDEADBEEFu;

Words edgeWords()
{
    auto words = Words {};

    for (auto magnitude: {0.f,
                          0x1p-149f,
                          0x1p-126f,
                          0x1.fffffep-26f,
                          0.25f,
                          0x1.fffffep-2f,
                          0.5f,
                          0x1.fffffep-1f,
                          1.f,
                          1.5f,
                          2.5f,
                          3.25f,
                          0x1.fffffep21f,
                          0x1.fffffep22f,
                          0x1p23f,
                          0x1.fffffep30f,
                          0x1p31f,
                          0x1.fffffep31f,
                          0x1p32f,
                          std::numeric_limits<float>::max(),
                          infinity,
                          std::numeric_limits<float>::quiet_NaN()})
    {
        words.push_back(bitsOf(magnitude));
        words.push_back(bitsOf(magnitude) | 0x80000000u);
    }

    for (auto integer: {1u,
                        2u,
                        31u,
                        32u,
                        33u,
                        0x00FFFFFFu,
                        0x01000001u,
                        0x12345678u,
                        0x7FFFFFFFu,
                        0x80000001u,
                        0xFFFFFF7Fu,
                        0xFFFFFFFFu})
        words.push_back(integer);

    return words;
}

struct Bits
{
    static bool agree(Word a, Word b) { return a == b; }
};

// Which of two NaNs an operation returns is the compiler's choice.
struct FloatBits
{
    static bool agree(Word a, Word b)
    {
        return a == b || (holdsNaN(a) && holdsNaN(b));
    }
};

template <typename Agree>
bool sameRow(const char* name, const Words& actual, const Words& expected)
{
    for (auto lane = 0; lane < actual.size(); ++lane)
    {
        if (Agree::agree(actual[lane], expected[lane]))
            continue;

        Console::print(Strings::format("{}, lane {}: {:08x}, expected {:08x}",
                                       name,
                                       lane,
                                       actual[lane],
                                       expected[lane]));
        return false;
    }

    return true;
}

// Past `count` the row must keep what it held.
template <typename Agree, typename Run, typename Reference>
void checkRow(const char* name, int count, Run run, Reference reference)
{
    auto actual = makeUInts(count + 1, guardWord);
    auto expected = makeUInts(count + 1, guardWord);
    run(actual.data(), count);

    for (auto lane = 0; lane < count; ++lane)
        expected[lane] = reference(lane);

    check(sameRow<Agree>(name, actual, expected));
}

// Every count up to two of the widest vectors and a tail, then the whole row.
template <typename Check>
void forEachCount(int whole, Check checkCount)
{
    for (auto count = 0; count < std::min(whole, 36); ++count)
        checkCount(count);

    checkCount(whole);
}

template <typename Agree = Bits, typename Reference>
void checkMap(const char* name, LaneKernels::Map LaneKernels::* row, Reference one)
{
    const auto a = edgeWords();

    for (const auto& kernels: esimd::runnableKernels<LaneKernels>())
    {
        auto kernel = kernels.*row;

        forEachCount(a.size(),
                     [&](int count)
                     {
                         auto expected = [&](int lane) { return one(a[lane]); };

                         checkRow<Agree>(
                             name,
                             count,
                             [&](Word* out, int lanes)
                             { kernel(out, a.data(), lanes); },
                             expected);

                         checkRow<Agree>(
                             name,
                             count,
                             [&](Word* out, int lanes)
                             {
                                 std::copy_n(a.data(), lanes, out);
                                 kernel(out, out, lanes);
                             },
                             expected);
                     });
    }
}

struct Pairs
{
    Pairs()
    {
        const auto words = edgeWords();

        for (auto first: words)
        {
            for (auto second: words)
            {
                a.push_back(first);
                b.push_back(second);
            }
        }
    }

    Words a;
    Words b;
};

template <typename Agree, typename Reference>
void checkZipRow(const char* name, LaneKernels::Zip kernel, Reference one)
{
    const auto pairs = Pairs {};

    forEachCount(pairs.a.size(),
                 [&](int count)
                 {
                     checkRow<Agree>(
                         name,
                         count,
                         [&](Word* out, int lanes)
                         { kernel(out, pairs.a.data(), pairs.b.data(), lanes); },
                         [&](int lane)
                         { return one(pairs.a[lane], pairs.b[lane]); });
                 });
}

template <typename Agree = Bits, typename Reference>
void checkZip(const char* name, LaneKernels::Zip LaneKernels::* row, Reference one)
{
    for (const auto& kernels: esimd::runnableKernels<LaneKernels>())
        checkZipRow<Agree>(name, kernels.*row, one);
}

struct Triples
{
    Triples()
    {
        const auto words = edgeWords();

        for (auto first: words)
        {
            for (auto second: words)
            {
                for (auto third: words)
                {
                    a.push_back(first);
                    b.push_back(second);
                    c.push_back(third);
                }
            }
        }
    }

    Words a;
    Words b;
    Words c;
};

template <typename Agree = Bits, typename Reference>
void checkZip3(const char* name, LaneKernels::Zip3 LaneKernels::* row, Reference one)
{
    const auto triples = Triples {};
    const auto& [a, b, c] = triples;

    for (const auto& kernels: esimd::runnableKernels<LaneKernels>())
        forEachCount(
            a.size(),
            [&](int count)
            {
                checkRow<Agree>(
                    name,
                    count,
                    [&](Word* out, int lanes)
                    { (kernels.*row)(out, a.data(), b.data(), c.data(), lanes); },
                    [&](int lane) { return one(a[lane], b[lane], c[lane]); });
            });
}

// one(held, a, b), where held is what the row held.
template <typename Agree = Bits, typename Reference>
void checkUpdate(const char* name,
                 LaneKernels::Zip LaneKernels::* row,
                 Reference one)
{
    const auto triples = Triples {};
    const auto& [held, a, b] = triples;

    for (const auto& kernels: esimd::runnableKernels<LaneKernels>())
        forEachCount(held.size(),
                     [&](int count)
                     {
                         checkRow<Agree>(
                             name,
                             count,
                             [&](Word* out, int lanes)
                             {
                                 std::copy_n(held.data(), lanes, out);
                                 (kernels.*row)(out, a.data(), b.data(), lanes);
                             },
                             [&](int lane)
                             { return one(held[lane], a[lane], b[lane]); });
                     });
}

float asFloat(Word word)
{
    return std::bit_cast<float>(word);
}

template <typename Function>
auto onFloats(Function function)
{
    return [function](auto... words) { return bitsOf(function(asFloat(words)...)); };
}

template <typename Function>
auto onSigned(Function function)
{
    return [function](auto... words)
    { return bitsOf(function(signedOf(words)...)); };
}

Word maskWord(bool condition)
{
    return condition ? 0xFFFFFFFFu : 0u;
}

float fractOf(float x)
{
    auto result = x - std::floor(x);
    return result >= 1.f ? 0x1.fffffep-1f : result;
}

float signOf(float x)
{
    if (x > 0.f)
        return 1.f;

    if (x < 0.f)
        return -1.f;

    return x == x ? x : 0.f;
}

float clampOf(float x, float low, float high)
{
    return Lanes::minimum(Lanes::maximum(x, low), high);
}

float smoothstepOf(float edge0, float edge1, float x)
{
    auto t = clampOf((x - edge0) / (edge1 - edge0), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}

float refractOf(float cosine, float incident, float normal, float eta)
{
    auto k = 1.f - eta * eta * (1.f - cosine * cosine);

    if (k < 0.f)
        return 0.f;

    return eta * incident - (eta * cosine + std::sqrt(k)) * normal;
}

void checkRefract(float eta)
{
    const auto triples = Triples {};
    const auto& [cosines, incidents, normals] = triples;
    const auto etas = makeUInts(cosines.size(), bitsOf(eta));

    for (const auto& kernels: esimd::runnableKernels<LaneKernels>())
        forEachCount(cosines.size(),
                     [&](int count)
                     {
                         checkRow<FloatBits>(
                             "refract",
                             count,
                             [&](Word* out, int lanes)
                             {
                                 std::copy_n(cosines.data(), lanes, out);
                                 kernels.refract(out,
                                                 incidents.data(),
                                                 normals.data(),
                                                 etas.data(),
                                                 lanes);
                             },
                             [&](int lane)
                             {
                                 return bitsOf(refractOf(asFloat(cosines[lane]),
                                                         asFloat(incidents[lane]),
                                                         asFloat(normals[lane]),
                                                         eta));
                             });
                     });
}

std::int32_t intOf(float x)
{
    if (x != x)
        return 0;

    if (x >= 0x1p31f)
        return std::numeric_limits<std::int32_t>::max();

    if (x < -0x1p31f)
        return std::numeric_limits<std::int32_t>::min();

    return static_cast<std::int32_t>(x);
}

std::uint32_t uintOf(float x)
{
    if (!(x > 0.f))
        return 0u;

    return x >= 0x1p32f ? 0xFFFFFFFFu : static_cast<std::uint32_t>(x);
}

template <typename T>
struct Relations
{
    using Function = bool (*)(T, T);

    static constexpr Function inOrder[LaneKernels::relations] = {
        [](T a, T b) { return a < b; },
        [](T a, T b) { return a <= b; },
        [](T a, T b) { return a > b; },
        [](T a, T b) { return a >= b; },
        [](T a, T b) { return a == b; },
        [](T a, T b) { return a != b; }};
};

template <typename T>
void checkRelations(const char* name,
                    LaneKernels::Zip (LaneKernels::*rows)[LaneKernels::relations])
{
    for (const auto& kernels: esimd::runnableKernels<LaneKernels>())
        for (auto relation = 0; relation < LaneKernels::relations; ++relation)
            checkZipRow<Bits>(
                name,
                (kernels.*rows)[relation],
                [&](Word a, Word b)
                {
                    auto holds = Relations<T>::inOrder[relation];
                    return maskWord(holds(std::bit_cast<T>(a), std::bit_cast<T>(b)));
                });
}

auto tRounding = test("LaneKernels/rounding") = []
{
    checkMap<FloatBits>("floor",
                        &LaneKernels::floor,
                        onFloats([](float x) { return std::floor(x); }));
    checkMap<FloatBits>(
        "ceil", &LaneKernels::ceil, onFloats([](float x) { return std::ceil(x); }));
    checkMap<FloatBits>("trunc",
                        &LaneKernels::trunc,
                        onFloats([](float x) { return std::trunc(x); }));
    checkMap<FloatBits>("round",
                        &LaneKernels::round,
                        onFloats([](float x) { return std::round(x); }));
    checkMap<FloatBits>("fract", &LaneKernels::fract, onFloats(fractOf));
};

auto tFloatMaps = test("LaneKernels/oneFloat") = []
{
    checkMap(
        "negate", &LaneKernels::negateF, [](Word a) { return a ^ 0x80000000u; });
    checkMap("abs", &LaneKernels::absF, [](Word a) { return a & 0x7FFFFFFFu; });
    checkMap("sign", &LaneKernels::signF, onFloats(signOf));
    checkMap<FloatBits>(
        "sqrt", &LaneKernels::sqrt, onFloats([](float x) { return std::sqrt(x); }));
    checkMap<FloatBits>("reciprocalSqrt",
                        &LaneKernels::reciprocalSqrt,
                        onFloats([](float x) { return 1.f / std::sqrt(x); }));
};

auto tFloatArithmetic = test("LaneKernels/twoFloats") = []
{
    checkZip<FloatBits>(
        "add", &LaneKernels::addF, onFloats([](float a, float b) { return a + b; }));
    checkZip<FloatBits>("subtract",
                        &LaneKernels::subtractF,
                        onFloats([](float a, float b) { return a - b; }));
    checkZip<FloatBits>("multiply",
                        &LaneKernels::multiplyF,
                        onFloats([](float a, float b) { return a * b; }));
    checkZip<FloatBits>("divide",
                        &LaneKernels::divideF,
                        onFloats([](float a, float b) { return a / b; }));
    checkZip("min", &LaneKernels::minF, onFloats(Lanes::minimum));
    checkZip("max", &LaneKernels::maxF, onFloats(Lanes::maximum));
    checkZip("step",
             &LaneKernels::step,
             onFloats([](float edge, float x) { return x < edge ? 0.f : 1.f; }));
};

auto tThreeFloats = test("LaneKernels/threeFloats") = []
{
    checkZip3("clamp", &LaneKernels::clamp, onFloats(clampOf));
    checkZip3<FloatBits>(
        "mix",
        &LaneKernels::mix,
        onFloats([](float a, float b, float t) { return a + (b - a) * t; }));
    checkZip3<FloatBits>(
        "smoothstep", &LaneKernels::smoothstep, onFloats(smoothstepOf));
    checkZip3<FloatBits>(
        "fusedMultiplyAdd",
        &LaneKernels::fusedMultiplyAdd,
        onFloats([](float a, float b, float c) { return std::fma(a, b, c); }));
    checkUpdate<FloatBits>(
        "addProduct",
        &LaneKernels::addProduct,
        onFloats([](float sum, float a, float b) { return sum + a * b; }));
    checkUpdate<FloatBits>(
        "subtractProduct",
        &LaneKernels::subtractProduct,
        onFloats([](float sum, float a, float b) { return sum - a * b; }));
    checkUpdate<FloatBits>("addSquaredDifference",
                           &LaneKernels::addSquaredDifference,
                           onFloats([](float sum, float a, float b)
                                    { return sum + (a - b) * (a - b); }));
};

auto tGeometric = test("LaneKernels/geometricFunctions") = []
{
    checkUpdate<FloatBits>("reflect",
                           &LaneKernels::reflect,
                           onFloats([](float cosine, float incident, float normal)
                                    { return incident - 2.f * cosine * normal; }));
    checkZip("faceForward",
             &LaneKernels::faceForward,
             onFloats([](float cosine, float normal)
                      { return cosine < 0.f ? normal : -normal; }));

    for (auto eta: {0.f, 0.75f, 1.5f, -1.f, infinity})
        checkRefract(eta);
};

auto tIntegers = test("LaneKernels/integers") = []
{
    checkMap("negate", &LaneKernels::negateI, [](Word a) { return 0u - a; });
    checkMap("abs",
             &LaneKernels::absS,
             [](Word a) { return signedOf(a) < 0 ? 0u - a : a; });
    checkMap("bitNot", &LaneKernels::bitNot, [](Word a) { return ~a; });

    checkZip("add", &LaneKernels::addI, [](Word a, Word b) { return a + b; });
    checkZip(
        "subtract", &LaneKernels::subtractI, [](Word a, Word b) { return a - b; });
    checkZip(
        "multiply", &LaneKernels::multiplyI, [](Word a, Word b) { return a * b; });
    checkZip("bitAnd", &LaneKernels::bitAnd, [](Word a, Word b) { return a & b; });
    checkZip("bitOr", &LaneKernels::bitOr, [](Word a, Word b) { return a | b; });
    checkZip("bitXor", &LaneKernels::bitXor, [](Word a, Word b) { return a ^ b; });
    checkZip("equalBits",
             &LaneKernels::equalBits,
             [](Word a, Word b) { return ~(a ^ b); });
    checkZip("shiftLeft",
             &LaneKernels::shiftLeft,
             [](Word a, Word b) { return a << (b & 31u); });
    checkZip("shiftRightU",
             &LaneKernels::shiftRightU,
             [](Word a, Word b) { return a >> (b & 31u); });
    checkZip("shiftRightS",
             &LaneKernels::shiftRightS,
             [](Word a, Word b) { return bitsOf(signedOf(a) >> (b & 31u)); });
    checkZip(
        "minU", &LaneKernels::minU, [](Word a, Word b) { return a < b ? a : b; });
    checkZip(
        "maxU", &LaneKernels::maxU, [](Word a, Word b) { return a > b ? a : b; });
    checkZip("minS",
             &LaneKernels::minS,
             onSigned([](std::int32_t a, std::int32_t b) { return a < b ? a : b; }));
    checkZip("maxS",
             &LaneKernels::maxS,
             onSigned([](std::int32_t a, std::int32_t b) { return a > b ? a : b; }));
};

auto tComparisons = test("LaneKernels/comparisons") = []
{
    checkRelations<float>("compareF", &LaneKernels::compareF);
    checkRelations<std::uint32_t>("compareU", &LaneKernels::compareU);
    checkRelations<std::int32_t>("compareS", &LaneKernels::compareS);
};

auto tConversions = test("LaneKernels/conversions") = []
{
    checkMap("floatFromU",
             &LaneKernels::floatFromU,
             [](Word a) { return bitsOf(static_cast<float>(a)); });
    checkMap("floatFromS",
             &LaneKernels::floatFromS,
             onSigned([](std::int32_t a) { return static_cast<float>(a); }));
    checkMap("floatFromMask",
             &LaneKernels::floatFromMask,
             [](Word a) { return bitsOf(a != 0 ? 1.f : 0.f); });
    checkMap("intFromF", &LaneKernels::intFromF, onFloats(intOf));
    checkMap("uintFromF", &LaneKernels::uintFromF, onFloats(uintOf));
};

auto tSelection = test("LaneKernels/selection") = []
{
    checkZip3("select",
              &LaneKernels::select,
              [](Word mask, Word whenSet, Word whenClear)
              { return (whenSet & mask) | (whenClear & ~mask); });
    checkUpdate("blend",
                &LaneKernels::blend,
                [](Word kept, Word value, Word mask)
                { return (value & mask) | (kept & ~mask); });
};
} // namespace
} // namespace LaneKernelTests
