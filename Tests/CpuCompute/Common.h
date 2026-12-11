#pragma once

#include <eacp/Core/Platform/Platform.h>
#include <eacp/Core/Threads/Thread.h>
#include <eacp/Core/Utils/Console.h>
#include <eacp/Core/Utils/Format.h>
#include <eacp/Core/Utils/Strings.h>
#include <eacp/GPU/CpuCompute/CpuCompute.h>

#include <atomic>
#include <bit>
#include <cstdint>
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

// Word for word, printing the first difference after `context`.
inline bool sameWords(const Words& a, const Words& b, std::string_view context = {})
{
    if (a.size() != b.size())
        return false;

    for (auto i = 0; i < a.size(); ++i)
    {
        if (a[i] != b[i])
        {
            Console::print(Strings::format(
                "    {}word {} is 0x{:08x}, not 0x{:08x}", context, i, a[i], b[i]));
            return false;
        }
    }

    return true;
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

        if constexpr (Platform::hasThreads())
            threads.create(runRange);
        else
            runRange();
    }

    for (auto& thread: threads)
        thread.join();

    return failures.load() == 0;
}
} // namespace CpuComputeTests
