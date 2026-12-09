#include <eacp/Core/Utils/Random.h>

#include <NanoTest/NanoTest.h>

#include <array>

using namespace nano;

namespace RandomTests
{
constexpr auto draws = 1000;

template <int Size>
std::array<int, Size> countIntegerDraws(eacp::Random& random)
{
    auto counts = std::array<int, Size> {};

    for (auto i = 0; i < draws; ++i)
    {
        auto value = random.get(0, Size - 1);

        if (value >= 0 && value < Size)
            ++counts[value];
    }

    return counts;
}

auto tIntegerRangeIncludesMax = test("Random/get/integerRangeIncludesMax") = []
{
    auto random = eacp::Random(42);
    auto counts = countIntegerDraws<3>(random);

    auto total = 0;

    for (auto count: counts)
    {
        check(count > 0);
        total += count;
    }

    check(total == draws);
};

auto tIndexDrawsReachLastElement = test("Random/get/indexDrawsReachLastElement") = []
{
    auto random = eacp::Random(7);
    auto counts = countIntegerDraws<5>(random);

    check(counts.back() > 0);
};

auto tSingleValueRange = test("Random/get/singleValueRange") = []
{
    auto random = eacp::Random(1);

    for (auto i = 0; i < 100; ++i)
        check(random.get(4, 4) == 4);
};

auto tFloatingRangeExcludesMax = test("Random/get/floatingRangeExcludesMax") = []
{
    auto random = eacp::Random(3);

    for (auto i = 0; i < draws; ++i)
    {
        auto value = random.get(0.0, 1.0);
        check(value >= 0.0 && value < 1.0);
    }
};
} // namespace RandomTests
