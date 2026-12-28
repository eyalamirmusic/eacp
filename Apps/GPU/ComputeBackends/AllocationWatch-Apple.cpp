#include "AllocationWatch.h"

#include <dlfcn.h>

namespace ComputeBackendsDemo
{
namespace
{
// malloc_logger_t and its event types, from libmalloc's stack_logging.h, which
// the SDK does not ship.
using MallocLogger = void (*)(std::uint32_t type,
                              std::uintptr_t arg1,
                              std::uintptr_t arg2,
                              std::uintptr_t arg3,
                              std::uintptr_t result,
                              std::uint32_t framesToSkip);

constexpr auto allocateEvent = std::uint32_t {2};
constexpr auto deallocateEvent = std::uint32_t {4};

constinit auto previousLogger = std::atomic<MallocLogger> {nullptr};

void logHeapCall(std::uint32_t type,
                 std::uintptr_t arg1,
                 std::uintptr_t arg2,
                 std::uintptr_t arg3,
                 std::uintptr_t result,
                 std::uint32_t framesToSkip)
{
    if (auto previous = previousLogger.load())
        previous(type, arg1, arg2, arg3, result, framesToSkip + 1);

    if ((type & (allocateEvent | deallocateEvent)) != 0)
        Detail::noteHeapCall();
}
} // namespace

bool Detail::installHeapHook()
{
    auto* slot = (MallocLogger*) dlsym(RTLD_DEFAULT, "malloc_logger");

    if (slot == nullptr)
        return false;

    previousLogger.store(__atomic_load_n(slot, __ATOMIC_ACQUIRE));
    __atomic_store_n(slot, logHeapCall, __ATOMIC_RELEASE);
    return true;
}
} // namespace ComputeBackendsDemo
