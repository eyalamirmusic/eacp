#pragma once

#include <eacp/Core/Platform/Platform.h>
#include <eacp/Core/Threads/Thread.h>
#include <eacp/Core/Utils/Console.h>
#include <eacp/Core/Utils/Format.h>
#include <eacp/Core/Utils/Strings.h>
#include <eacp/GPU/CpuCompute/CpuCompute.h>

#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string_view>
#include <type_traits>

namespace CpuComputeTests
{
using namespace eacp;
using namespace eacp::GPU::CpuCompute;

using Words = Vector<std::uint32_t>;

inline Vector<float> makeFloats(int count, float value)
{
    auto values = Vector<float> {};
    values.resize(count, value);
    return values;
}

inline Words makeUInts(int count, std::uint32_t value)
{
    auto values = Words {};
    values.resize(count, value);
    return values;
}

template <typename T>
    requires(sizeof(T) == sizeof(std::uint32_t) && std::is_trivially_copyable_v<T>)
std::uint32_t bitsOf(T value)
{
    return std::bit_cast<std::uint32_t>(value);
}

inline Words bitsOf(const Vector<float>& values)
{
    return EA::Vectors::transform(values, [](float value) { return bitsOf(value); });
}

inline bool sameBits(float a, float b)
{
    return bitsOf(a) == bitsOf(b);
}

inline std::int32_t signedOf(std::uint32_t word)
{
    return std::bit_cast<std::int32_t>(word);
}

// How many floats lie between the two, either way; two NaNs are equal.
inline std::int64_t ulpsBetween(float a, float b)
{
    if (a != a && b != b)
        return 0;

    auto ordered = [](float value)
    {
        auto bits = signedOf(bitsOf(value));
        auto magnitude = std::int64_t {bits & 0x7fffffff};
        return bits < 0 ? -magnitude : magnitude;
    };

    return std::abs(ordered(a) - ordered(b));
}

// Between a transcendental the executor evaluates and the std:: one, whose own
// error depends on the C library.
constexpr auto transcendentalToleranceUlps = std::int64_t {4};

constexpr auto ulpBelowOne = 0x1p-24;

// The documented absolute error of the executor's sin or cos of `argument`.
inline double sineErrorBound(double argument)
{
    auto magnitude = std::fabs(argument);

    if (magnitude <= 65536.0)
        return 2.3e-7;

    return magnitude <= 205000.0 ? 2.2e-6 : magnitude * ulpBelowOne;
}

// The absolute difference allowed between the executor's sin or cos of
// `argument` and the single-precision std:: one.
inline double sineTolerance(double argument)
{
    constexpr auto stdError = ulpBelowOne;
    return sineErrorBound(argument) + stdError;
}

// Both sides' rounding of the few additions and products that combine sines.
constexpr auto sineSumRounding = 0x1p-22;

// sin(phase) + sin(phase * 2) / 2 + sin(phase * 3) / 3
inline double toneTolerance(double phase)
{
    return sineTolerance(phase) + sineTolerance(phase * 2.0) / 2.0
           + sineTolerance(phase * 3.0) / 3.0 + sineSumRounding;
}

// sin(x) * cos(x * 1.7) + sin(x * 0.3) / 2, shaped by a slope of at most one
inline double mixTolerance(double x)
{
    return sineTolerance(x) + sineTolerance(x * 1.7) + sineTolerance(x * 0.3) / 2.0
           + sineSumRounding;
}

// The element at `index`, or `fallback` past either end: an unsigned index
// that wrapped below zero reads as past the end.
template <typename T>
T elementOr(const Vector<T>& values,
            std::int64_t index,
            std::type_identity_t<T> fallback = {})
{
    return index >= 0 && index < values.size() ? values[(int) index] : fallback;
}

inline bool refusedNaming(const Executor& executor, std::string_view name)
{
    return !executor.isValid() && Strings::contains(executor.reason(), name);
}

inline bool holdsNaN(std::uint32_t word)
{
    constexpr auto infinity = 0x7f800000u;
    return (word & 0x7fffffffu) > infinity;
}

// Whether every pair of words matches, printing the first that does not after
// `context`.
template <typename Matches>
bool wordsMatch(const Words& a,
                const Words& b,
                std::string_view context,
                const Matches& matches)
{
    if (a.size() != b.size())
        return false;

    for (auto i = 0; i < a.size(); ++i)
    {
        if (!matches(a[i], b[i]))
        {
            Console::print(Strings::format(
                "    {}word {} is 0x{:08x}, not 0x{:08x}", context, i, a[i], b[i]));
            return false;
        }
    }

    return true;
}

inline bool sameWords(const Words& a, const Words& b, std::string_view context = {})
{
    return wordsMatch(
        a, b, context, [](std::uint32_t x, std::uint32_t y) { return x == y; });
}

// For the results of float arithmetic: a NaN matches a NaN of any sign and
// payload, and every other word only itself.
inline bool
    sameWordsOrNaNs(const Words& a, const Words& b, std::string_view context = {})
{
    return wordsMatch(a,
                      b,
                      context,
                      [](std::uint32_t x, std::uint32_t y)
                      { return x == y || (holdsNaN(x) && holdsNaN(y)); });
}

struct GroupRange
{
    std::int64_t first = 0;
    std::int64_t count = 0;
};

// `total` groups cut into `parts` ranges as near equal as can be.
inline Vector<GroupRange> evenRanges(std::int64_t total, int parts)
{
    auto ranges = Vector<GroupRange> {};

    for (auto part = 0; part < parts; ++part)
    {
        auto first = total * part / parts;
        auto end = total * (part + 1) / parts;
        ranges.add({first, end - first});
    }

    return ranges;
}

// Each range on a thread of its own, each thread in a workspace of its own;
// one after another on the calling thread where there are no threads.
inline bool runOnThreads(const Executor& executor,
                         const PreparedDispatch& prepared,
                         const Vector<GroupRange>& ranges)
{
    auto failures = std::atomic<int> {0};
    auto threads = Vector<Threads::Thread> {};

    for (auto range: ranges)
    {
        auto runRange = [&executor, &prepared, &failures, range]
        {
            auto workspace = Workspace {executor.plan()};

            if (!executor.dispatchGroups(
                    prepared, range.first, range.count, workspace))
                failures.fetch_add(1);
        };

        if (Platform::hasThreads())
            threads.create(runRange);
        else
            runRange();
    }

    for (auto& thread: threads)
        thread.join();

    return failures.load() == 0;
}
} // namespace CpuComputeTests
