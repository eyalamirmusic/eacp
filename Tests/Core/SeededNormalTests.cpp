#include "Common.h"

#include <cmath>

using namespace nano;
using eacp::SeededNormal;

namespace SeededNormalTests
{
bool isNear(float value, float expected)
{
    return std::abs(value - expected) < 1e-5f;
}

auto tKnownSequence = test("SeededNormal/knownSequence") = []
{
    auto normal = SeededNormal {1u};

    for (auto expected:
         {-0.0342673212f, -1.2926085f, -2.50006747f, 0.911466599f, 0.0877224654f})
        check(isNear(normal.next(), expected));
};

auto tSameSeedRepeats = test("SeededNormal/sameSeedRepeats") = []
{
    auto first = SeededNormal {42u};
    auto second = SeededNormal {42u};

    for (auto i = 0; i < 100; ++i)
        check(first.next() == second.next());
};

auto tSeedsDiffer = test("SeededNormal/seedsDiffer") = []
{
    auto first = SeededNormal {1u};
    auto second = SeededNormal {2u};
    check(first.next() != second.next());
};

auto tStandardMoments = test("SeededNormal/standardMoments") = []
{
    constexpr auto count = 100000;
    auto normal = SeededNormal {7u};
    auto sum = 0.0;
    auto sumOfSquares = 0.0;

    for (auto i = 0; i < count; ++i)
    {
        auto value = (double) normal.next();
        sum += value;
        sumOfSquares += value * value;
    }

    auto mean = sum / count;
    auto variance = sumOfSquares / count - mean * mean;
    check(std::abs(mean) < 0.02);
    check(std::abs(variance - 1.0) < 0.02);
};
} // namespace SeededNormalTests
