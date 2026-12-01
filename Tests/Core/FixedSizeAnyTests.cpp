#include "Common.h"

#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Utils/FixedSizeAny.h>

#include <cstdint>
#include <string>

using namespace nano;

namespace FixedSizeAnyTests
{
using eacp::FixedSizeAny;
using eacp::inPlaceType;

struct DestructionCounter
{
    explicit DestructionCounter(int& countToUse)
        : count(countToUse)
    {
    }

    ~DestructionCounter() { ++count; }

    int& count;
};

struct alignas(64) OverAligned
{
    unsigned char bytes[64] {};
};

struct Pinned
{
    explicit Pinned(int valueToUse)
        : value(valueToUse)
    {
    }

    Pinned(const Pinned&) = delete;
    Pinned& operator=(const Pinned&) = delete;

    int value;
};

auto tEmptyByDefault = test("FixedSizeAny/isEmptyByDefault") = []
{
    auto any = FixedSizeAny<16> {};
    check(!any.hasValue());
    check(!any.holds<int>());
};

auto tEmplaceAndGet = test("FixedSizeAny/emplaceAndGet") = []
{
    auto any = FixedSizeAny<16> {};
    auto& value = any.emplace<int>(42);

    check(any.hasValue());
    check(any.holds<int>());
    check(!any.holds<long>());
    check(value == 42);
    check(&value == &any.get<int>());

    any.get<int>() = 7;
    const auto& constAny = any;
    check(constAny.get<int>() == 7);
};

auto tInPlace = test("FixedSizeAny/constructsInPlace") = []
{
    auto any = FixedSizeAny<sizeof(std::string), alignof(std::string)> {
        inPlaceType<std::string>, 3, 'x'};

    check(any.holds<std::string>());
    check(any.get<std::string>() == "xxx");
};

auto tReplace = test("FixedSizeAny/replacingDestroysTheOldValue") = []
{
    auto destroyed = 0;
    auto any = FixedSizeAny<sizeof(DestructionCounter)> {};

    any.emplace<DestructionCounter>(destroyed);
    check(destroyed == 0);

    any.emplace<int>(1);
    check(destroyed == 1);
    check(any.get<int>() == 1);
};

auto tDestructor = test("FixedSizeAny/destructorDestroysTheValue") = []
{
    auto destroyed = 0;

    {
        auto any = FixedSizeAny<sizeof(DestructionCounter)> {};
        any.emplace<DestructionCounter>(destroyed);
    }

    check(destroyed == 1);

    {
        auto empty = FixedSizeAny<sizeof(DestructionCounter)> {};
    }

    check(destroyed == 1);
};

auto tReset = test("FixedSizeAny/resetDestroysOnceAndEmpties") = []
{
    auto destroyed = 0;
    auto any = FixedSizeAny<sizeof(DestructionCounter)> {};

    any.emplace<DestructionCounter>(destroyed);
    any.reset();
    check(destroyed == 1);
    check(!any.hasValue());

    any.reset();
    check(destroyed == 1);
};

auto tAlignment = test("FixedSizeAny/honoursAlignment") = []
{
    auto any = FixedSizeAny<sizeof(OverAligned), alignof(OverAligned)> {};
    auto& value = any.emplace<OverAligned>();
    auto address = reinterpret_cast<std::uintptr_t>(&value);

    check(address % alignof(OverAligned) == 0);
    check(alignof(decltype(any)) >= alignof(OverAligned));
};

auto tString = test("FixedSizeAny/holdsANonTrivialType") = []
{
    auto any = FixedSizeAny<sizeof(std::string), alignof(std::string)> {};
    auto longText = std::string(200, 'a');

    any.emplace<std::string>(longText);
    any.get<std::string>() += "b";
    check(any.get<std::string>().size() == 201);

    any.emplace<std::string>("short");
    check(any.get<std::string>() == "short");
};

auto tPinned = test("FixedSizeAny/holdsANonMovableType") = []
{
    using eacp::Threads::Mutex;

    auto any = FixedSizeAny<sizeof(Mutex), alignof(Mutex)> {};
    auto& mutex = any.emplace<Mutex>();

    check(mutex.tryLock());
    mutex.unlock();

    auto pinned = FixedSizeAny<sizeof(Pinned), alignof(Pinned)> {};
    pinned.emplace<Pinned>(5);
    check(pinned.get<Pinned>().value == 5);
};
} // namespace FixedSizeAnyTests
