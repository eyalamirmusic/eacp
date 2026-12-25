#include "../Utils/WinInclude.h"

#include "ThreadUtils-Windows.h"
#include "MainThread.h"
#include "../Utils/Singleton.h"
#include "../Utils/Strings.h"

#include <atomic>
#include <crtdbg.h>
#include <cstdlib>

namespace eacp::Threads
{

struct MainThreadState
{
    const DWORD initialThreadId = GetCurrentThreadId();
    std::atomic<bool> keepsWindowsErrorReportingOn {false};
};

static MainThreadState& getMainThreadState()
{
    return Singleton::get<MainThreadState>();
}

[[maybe_unused]] static MainThreadState& mainThreadStateInit = getMainThreadState();

bool Detail::isDefaultMainThread()
{
    return GetCurrentThreadId() == getMainThreadState().initialThreadId;
}

UINT getMainThreadErrorMode()
{
    constexpr auto quietMode =
        UINT {SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX};

    if (getMainThreadState().keepsWindowsErrorReportingOn.load())
        return quietMode;

    return quietMode | SEM_NOGPFAULTERRORBOX;
}

void keepWindowsErrorReportingOn()
{
    getMainThreadState().keepsWindowsErrorReportingOn.store(true);
    SetErrorMode(GetErrorMode() & ~UINT {SEM_NOGPFAULTERRORBOX});
}

void initMainThread()
{
    SetErrorMode(getMainThreadErrorMode());

#ifndef NDEBUG
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
    _set_abort_behavior(_WRITE_ABORT_MSG, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif

    Detail::setCurrentThreadAsMain();
}

void shutdownMainThread() {}

void setCurrentThreadName(std::string_view name)
{
    using SetDescriptionFunction = HRESULT(WINAPI*)(HANDLE, PCWSTR);
    static const auto setDescription = procAddress<SetDescriptionFunction>(
        GetModuleHandleW(L"kernel32.dll"), "SetThreadDescription");

    if (setDescription != nullptr)
        setDescription(GetCurrentThread(), Strings::widen(name).c_str());
}

void setCurrentThreadPriority(ThreadPriority priority)
{
    auto level = THREAD_PRIORITY_NORMAL;

    if (priority == ThreadPriority::Low)
        level = THREAD_PRIORITY_BELOW_NORMAL;
    else if (priority == ThreadPriority::High)
        level = THREAD_PRIORITY_ABOVE_NORMAL;

    SetThreadPriority(GetCurrentThread(), level);
}

namespace
{
using AvSetMmThreadCharacteristicsFunction = HANDLE(WINAPI*)(LPCWSTR, LPDWORD);
using AvRevertMmThreadCharacteristicsFunction = BOOL(WINAPI*)(HANDLE);

struct ThreadMmcssLibrary
{
    ThreadMmcssLibrary()
    {
        auto* module =
            LoadLibraryExW(L"avrt.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);

        if (module == nullptr)
            return;

        setCharacteristics = procAddress<AvSetMmThreadCharacteristicsFunction>(
            module, "AvSetMmThreadCharacteristicsW");
        revertCharacteristics = procAddress<AvRevertMmThreadCharacteristicsFunction>(
            module, "AvRevertMmThreadCharacteristics");
    }

    bool isLoaded() const
    {
        return setCharacteristics != nullptr && revertCharacteristics != nullptr;
    }

    AvSetMmThreadCharacteristicsFunction setCharacteristics = nullptr;
    AvRevertMmThreadCharacteristicsFunction revertCharacteristics = nullptr;
};

const ThreadMmcssLibrary& threadMmcssLibrary()
{
    static const auto library = ThreadMmcssLibrary {};
    return library;
}

thread_local HANDLE threadMmcssHandle = nullptr;
} // namespace

bool setCurrentThreadRealtime(const RealtimeOptions&)
{
    const auto& mmcss = threadMmcssLibrary();

    if (threadMmcssHandle == nullptr && mmcss.isLoaded())
    {
        auto taskIndex = DWORD {0};
        threadMmcssHandle = mmcss.setCharacteristics(L"Pro Audio", &taskIndex);
    }

    if (threadMmcssHandle != nullptr)
        return true;

    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    return false;
}

void endCurrentThreadRealtime()
{
    if (threadMmcssHandle == nullptr)
        return;

    threadMmcssLibrary().revertCharacteristics(threadMmcssHandle);
    threadMmcssHandle = nullptr;
}

} // namespace eacp::Threads
