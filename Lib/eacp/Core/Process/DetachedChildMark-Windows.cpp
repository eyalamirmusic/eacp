#include "DetachedChildMark-Windows.h"
#include "../Utils/UniqueHandle-Windows.h"

#include <string>

namespace eacp::Processes
{
namespace
{
std::wstring detachedChildMarkNameFor(DWORD processId)
{
    return L"Local\\eacp-detached-child-" + std::to_wstring(processId);
}
} // namespace

void markAsDetachedChild(HANDLE suspendedChild, DWORD childProcessId)
{
    auto name = detachedChildMarkNameFor(childProcessId);
    auto mark =
        Windows::UniqueHandle {CreateEventW(nullptr, TRUE, FALSE, name.c_str())};

    if (!mark)
        return;

    auto markInChild = HANDLE {};
    DuplicateHandle(GetCurrentProcess(),
                    mark.get(),
                    suspendedChild,
                    &markInChild,
                    0,
                    FALSE,
                    DUPLICATE_SAME_ACCESS);
}

bool isCurrentProcessADetachedChild()
{
    auto name = detachedChildMarkNameFor(GetCurrentProcessId());
    auto mark = Windows::UniqueHandle {OpenEventW(SYNCHRONIZE, FALSE, name.c_str())};

    return mark.isValid();
}
} // namespace eacp::Processes
