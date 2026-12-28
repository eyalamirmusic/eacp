#include "AllocationWatch.h"

#include <crtdbg.h>

namespace ComputeBackendsDemo
{
#if defined(_DEBUG)
namespace
{
constinit auto previousHook = std::atomic<_CRT_ALLOC_HOOK> {nullptr};

int logHeapCall(int operation,
                void* block,
                std::size_t size,
                int blockType,
                long request,
                const unsigned char* file,
                int line)
{
    Detail::noteHeapCall();

    if (auto previous = previousHook.load())
        return previous(operation, block, size, blockType, request, file, line);

    return 1;
}
} // namespace

bool Detail::installHeapHook()
{
    previousHook.store(_CrtSetAllocHook(logHeapCall));
    return true;
}
#else
bool Detail::installHeapHook()
{
    return false;
}
#endif
} // namespace ComputeBackendsDemo
