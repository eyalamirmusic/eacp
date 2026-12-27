#pragma once

#include <atomic>
#include <cstdint>

namespace ComputeBackendsDemo
{
// Counts what the thread that made it allocates and frees while it lives. One
// at a time in the process.
class AllocationWatch
{
public:
    // Whether this build's heap reports its calls, which it does from the first
    // time this is called.
    static bool isSupported();

    // `heapCallsToUse` outlives it.
    explicit AllocationWatch(std::atomic<std::uint64_t>& heapCallsToUse);
    ~AllocationWatch();

    AllocationWatch(const AllocationWatch&) = delete;
    AllocationWatch& operator=(const AllocationWatch&) = delete;
};

namespace Detail
{
// Any thread; never allocates.
void noteHeapCall();
bool installHeapHook();
} // namespace Detail
} // namespace ComputeBackendsDemo
