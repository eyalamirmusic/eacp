#include "Common.h"

#include <eacp/Core/Threads/BlockRing.h>

#include <cstring>

using namespace nano;

namespace BlockRingTests
{
using eacp::Span;
using eacp::Threads::BlockRing;
using eacp::Threads::Thread;

bool push(BlockRing& ring, std::uint64_t value)
{
    auto record = ring.nextWritable();

    if (record.empty())
        return false;

    std::memcpy(record.data(), &value, sizeof(value));
    ring.commitWrite();
    return true;
}

bool pop(BlockRing& ring, std::uint64_t& value)
{
    auto record = ring.nextReadable();

    if (record.empty())
        return false;

    std::memcpy(&value, record.data(), sizeof(value));
    ring.commitRead();
    return true;
}

auto tFullAndEmpty = test("BlockRing/refusesWhenFullAndWhenEmpty") = []
{
    auto ring = BlockRing {sizeof(std::uint64_t), 3};
    auto value = std::uint64_t {0};
    check(!pop(ring, value));

    for (auto round = std::uint64_t {0}; round < 5; ++round)
    {
        for (auto i = std::uint64_t {0}; i < 3; ++i)
            check(push(ring, round * 3 + i));

        check(!push(ring, 999));

        for (auto i = std::uint64_t {0}; i < 3; ++i)
        {
            check(pop(ring, value));
            check(value == round * 3 + i);
        }

        check(!pop(ring, value));
    }
};

auto tRecordsAreAligned = test("BlockRing/recordsStartOnCacheLines") = []
{
    auto ring = BlockRing {65, 2};

    for (auto i = 0; i < 2; ++i)
    {
        auto record = ring.nextWritable();
        check(record.size() == 65);
        check(reinterpret_cast<std::uintptr_t>(record.data())
                  % BlockRing::cacheLineBytes
              == 0);
        ring.commitWrite();
    }
};

auto tAcrossThreads = test("BlockRing/keepsOrderAcrossThreads") = []
{
    if (!eacp::Platform::hasThreads())
        return;

    constexpr auto count = std::uint64_t {20000};
    auto ring = BlockRing {sizeof(std::uint64_t), 4};

    auto produce = [&]
    {
        for (auto i = std::uint64_t {0}; i < count; ++i)
            while (!push(ring, i))
                eacp::Threads::yieldCurrentThread();
    };

    auto producer = Thread {produce};
    auto mismatches = 0;

    for (auto expected = std::uint64_t {0}; expected < count; ++expected)
    {
        auto value = std::uint64_t {0};

        while (!pop(ring, value))
            eacp::Threads::yieldCurrentThread();

        if (value != expected)
            ++mismatches;
    }

    producer.join();
    check(mismatches == 0);
};
} // namespace BlockRingTests
