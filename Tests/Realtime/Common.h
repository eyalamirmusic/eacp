#pragma once

#include "StackTrace.h"

#include <eacp/Core/Core.h>

#include <NanoTest/NanoTest.h>
#include <ScopedMemoryAllocations/Allocations.h>

namespace RealtimeTests
{
inline bool isTracing()
{
    static const auto enabled = eacp::getEnvFlag("EACP_REALTIME_TRACE");
    return enabled;
}

struct ViolationTrace
{
    void print() const
    {
        eacp::Console::printError(eacp::Strings::format(
            "Realtime violation, {}, seen {} times:",
            isOwn ? "the executable's own" : "requested by another image",
            hits));
        stack.print();
    }

    StackTrace stack;
    bool isOwn = false;
    int hits = 1;
};

struct Violations
{
    static constexpr auto maxTraces = 32;

    void add(const StackTrace& stack, bool isOwn)
    {
        ++count;

        if (isOwn)
            ++ownCount;

        if (isTracing())
            addTrace({stack, isOwn});
    }

    void addTrace(const ViolationTrace& trace)
    {
        for (auto& known: traces)
        {
            if (known.stack == trace.stack)
            {
                ++known.hits;
                return;
            }
        }

        if (traces.size() < maxTraces)
            traces.add(trace);
    }

    // Everything the checker caught.
    int count = 0;

    // The part of count the executable's own code asked for.
    int ownCount = 0;

    eacp::Vector<ViolationTrace> traces;
};

// Bans allocating and freeing on the current thread while it lives, counting
// each breach into violations, which outlives it.
class AllocationProbe
{
public:
    explicit AllocationProbe(Violations& violationsToUse)
        : violations(violationsToUse)
        , scope(StackTrace::capture())
    {
        isTracing();
        EA::Allocations::setViolationHandler([this] { addViolation(); });
        EA::Allocations::setAllowedToAllocate(false);
    }

    ~AllocationProbe()
    {
        EA::Allocations::setAllowedToAllocate(true);
        EA::Allocations::setViolationHandler({});

        for (auto& trace: violations.traces)
            trace.print();
    }

    AllocationProbe(const AllocationProbe&) = delete;
    AllocationProbe& operator=(const AllocationProbe&) = delete;

private:
    void addViolation()
    {
        auto stack = StackTrace::capture();
        violations.add(stack, stack.isExecutablesOwnSince(scope));
    }

    Violations& violations;
    StackTrace scope;
};
} // namespace RealtimeTests
