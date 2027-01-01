#include "ProcessThreads-Windows.h"

#include <eacp/Core/Core.h>

#include <cstdio>
#include <cstring>
#include <process.h>
#include <string>
#include <vector>

// eacp's loop in a process of its own, for EventLoopTests-Windows.cpp, which
// reads what each mode prints. Only the first pass of the loop in a process
// installs the parent-death watchdog, and only a child has a parent the test
// controls.
//
// "run" (through Apps::runConsole) and "runFor" (one EventLoop::runFor pass,
// as a test runner flushing the loop does) print how many threads the C
// runtime started while the loop ran are still alive afterwards: the loop
// starts none. A program built with the static runtime could otherwise leave
// one still starting as it exits, entering the runtime after exit() has shut
// it down. Threads other libraries start for themselves are not counted.
//
// "wait" runs the loop until something quits it, then exits with
// quitExitCode. "parent" starts a "wait" child, prints its id once its loop is
// running, and exits when its own input closes: the parent whose exit the
// child's loop must notice. "parentOfKept" does the same with a "waitKept"
// child, an app whose constructor calls Apps::setQuitsWithParent(false).
//
// "detach" prints the process's handle count while the watchdog is installed,
// after detachCurrentThreadAsMain and after a later attach and loop pass.
namespace
{
using NtQueryInformationThreadFunc = LONG(NTAPI*)(HANDLE, int, void*, ULONG, ULONG*);

constexpr auto threadQuerySetWin32StartAddress = 9;
constexpr auto quitExitCode = 7;
constexpr auto loopRunningLine = "loop running";

HMODULE moduleAt(const void* address)
{
    auto module = HMODULE {};

    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS
                           | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       static_cast<LPCWSTR>(address),
                       &module);

    return module;
}

HMODULE startModuleOf(DWORD threadId)
{
    auto query = reinterpret_cast<NtQueryInformationThreadFunc>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationThread"));
    auto thread = eacp::Windows::UniqueHandle {
        OpenThread(THREAD_QUERY_INFORMATION, FALSE, threadId)};
    void* start = nullptr;

    if (thread && query != nullptr)
        query(thread.get(),
              threadQuerySetWin32StartAddress,
              &start,
              sizeof(start),
              nullptr);

    return start != nullptr ? moduleAt(start) : nullptr;
}

int countNewRuntimeThreads(const eacp::Vector<DWORD>& before)
{
    auto runtime = moduleAt(reinterpret_cast<const void*>(&_beginthreadex));

    return threadsOfThisProcess().countIf(
        [&](DWORD id)
        { return !before.contains(id) && startModuleOf(id) == runtime; });
}

int reportRuntimeThreadsLeft(bool throughRunFor, int argc, char* argv[])
{
    auto before = threadsOfThisProcess();

    if (throughRunFor)
        eacp::Threads::getEventLoop().runFor(eacp::Time::MS {0});
    else
        eacp::Apps::runConsole(argc, argv, [] { return 0; });

    eacp::Console::print(eacp::Strings::format("runtime threads left: {}",
                                               countNewRuntimeThreads(before)));
    return 0;
}

int runUntilQuit()
{
    eacp::Threads::callAsync([] { eacp::Console::print(loopRunningLine); });

    eacp::Threads::getEventLoop().run();
    return quitExitCode;
}

struct KeptRunningApp
{
    KeptRunningApp()
    {
        eacp::Apps::setQuitsWithParent(false);
        eacp::Console::print(loopRunningLine);
    }
};

std::wstring commandLineFor(const char* mode)
{
    auto path = std::wstring(MAX_PATH, L'\0');
    path.resize(GetModuleFileNameW(nullptr, path.data(), MAX_PATH));

    return L"\"" + path + L"\" " + eacp::Strings::widen(mode);
}

bool readUntilLoopRuns(HANDLE output)
{
    auto text = std::string {};
    char buffer[256];
    auto read = DWORD {};

    while (!eacp::Strings::contains(text, loopRunningLine))
    {
        if (!ReadFile(output, buffer, sizeof(buffer), &read, nullptr) || read == 0)
            return false;

        text.append(buffer, read);
    }

    return true;
}

void waitForInputToClose()
{
    while (std::fgetc(stdin) != EOF)
    {
    }
}

int startAChildThenExit(const char* childMode)
{
    auto security = SECURITY_ATTRIBUTES {sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    auto readEnd = eacp::Windows::UniqueHandle {};
    auto writeEnd = eacp::Windows::UniqueHandle {};

    if (!CreatePipe(readEnd.put(), writeEnd.put(), &security, 0))
        return 1;

    SetHandleInformation(readEnd.get(), HANDLE_FLAG_INHERIT, 0);
    auto inherited = writeEnd.get();

    // Only the pipe is inherited. The test's own pipes to this process are
    // inheritable too, and a child holding one would keep the test reading
    // this process's output until the child exits.
    auto attributesSize = SIZE_T {};
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attributesSize);
    auto attributes = std::vector<char>(attributesSize);
    auto* list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());

    if (!InitializeProcThreadAttributeList(list, 1, 0, &attributesSize)
        || !UpdateProcThreadAttribute(list,
                                      0,
                                      PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                      &inherited,
                                      sizeof(inherited),
                                      nullptr,
                                      nullptr))
        return 1;

    auto startup = STARTUPINFOEXW {};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdOutput = inherited;
    startup.StartupInfo.hStdError = inherited;
    startup.lpAttributeList = list;

    auto info = PROCESS_INFORMATION {};
    auto commandLine = commandLineFor(childMode);

    auto started = CreateProcessW(nullptr,
                                  commandLine.data(),
                                  nullptr,
                                  nullptr,
                                  TRUE,
                                  EXTENDED_STARTUPINFO_PRESENT,
                                  nullptr,
                                  nullptr,
                                  &startup.StartupInfo,
                                  &info);
    DeleteProcThreadAttributeList(list);

    if (!started)
        return 1;

    CloseHandle(info.hThread);
    CloseHandle(info.hProcess);
    writeEnd.reset();

    if (!readUntilLoopRuns(readEnd.get()))
        return 1;

    eacp::Console::print(eacp::Strings::concat("child ", info.dwProcessId));

    waitForInputToClose();
    return 0;
}

int handleCount()
{
    auto count = DWORD {};
    GetProcessHandleCount(GetCurrentProcess(), &count);
    return (int) count;
}

int reportHandlesAcrossDetach()
{
    auto passOfTheLoop = []
    { eacp::Threads::getEventLoop().runFor(eacp::Time::MS {0}); };

    passOfTheLoop();
    auto watching = handleCount();

    eacp::Threads::detachCurrentThreadAsMain();
    auto detached = handleCount();

    eacp::Threads::attachCurrentThreadAsMain();
    passOfTheLoop();
    auto again = handleCount();

    eacp::Console::print(eacp::Strings::format(
        "handles watching {} detached {} again {}", watching, detached, again));
    return 0;
}

bool isMode(int argc, char* argv[], const char* mode)
{
    return argc > 1 && std::strcmp(argv[1], mode) == 0;
}
} // namespace

int main(int argc, char* argv[])
{
    if (isMode(argc, argv, "wait"))
        return runUntilQuit();

    if (isMode(argc, argv, "parent"))
        return startAChildThenExit("wait");

    if (isMode(argc, argv, "waitKept"))
        return eacp::Apps::run<KeptRunningApp>();

    if (isMode(argc, argv, "parentOfKept"))
        return startAChildThenExit("waitKept");

    if (isMode(argc, argv, "detach"))
        return reportHandlesAcrossDetach();

    return reportRuntimeThreadsLeft(isMode(argc, argv, "runFor"), argc, argv);
}
