#include "AllocationWatch.h"

#include <thread>

namespace ComputeBackendsDemo
{
namespace
{
auto watchedThread = std::atomic<std::thread::id> {};
auto watchedHeapCalls = std::atomic<std::atomic<std::uint64_t>*> {nullptr};
} // namespace

bool AllocationWatch::isSupported()
{
    static const auto isInstalled = Detail::installHeapHook();
    return isInstalled;
}

AllocationWatch::AllocationWatch(std::atomic<std::uint64_t>& heapCallsToUse)
{
    isSupported();
    watchedHeapCalls.store(&heapCallsToUse);
    watchedThread.store(std::this_thread::get_id());
}

AllocationWatch::~AllocationWatch()
{
    watchedThread.store(std::thread::id {});
    watchedHeapCalls.store(nullptr);
}

void Detail::noteHeapCall()
{
    if (watchedThread.load() == std::this_thread::get_id())
        watchedHeapCalls.load()->fetch_add(1, std::memory_order_relaxed);
}
} // namespace ComputeBackendsDemo
