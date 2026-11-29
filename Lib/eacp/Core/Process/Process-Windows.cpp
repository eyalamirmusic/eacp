#include "Process.h"
#include "DetachedChildMark-Windows.h"
#include <algorithm>

#include "../Utils/Strings.h"
#include "../Utils/WinInclude.h"

#include <cwctype>
#include <mutex>
#include <thread>
#include <vector>

namespace eacp::Processes
{
namespace
{
// Quotes a single argument following the CommandLineToArgvW rules so that
// callers pass plain argument strings rather than a pre-escaped line.
std::wstring quoteArgument(const std::wstring& arg)
{
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos)
        return arg;

    auto result = std::wstring {L"\""};

    for (auto it = arg.begin();; ++it)
    {
        auto backslashes = 0;

        while (it != arg.end() && *it == L'\\')
        {
            ++it;
            ++backslashes;
        }

        if (it == arg.end())
        {
            result.append(backslashes * 2, L'\\');
            break;
        }
        else if (*it == L'"')
        {
            result.append(backslashes * 2 + 1, L'\\');
            result.push_back(L'"');
        }
        else
        {
            result.append(backslashes, L'\\');
            result.push_back(*it);
        }
    }

    result.push_back(L'"');
    return result;
}

std::wstring buildCommandLine(const std::string& executable,
                              const Vector<std::string>& arguments)
{
    auto line = quoteArgument(Strings::widen(executable));

    for (const auto& arg: arguments)
    {
        line.push_back(L' ');
        line.append(quoteArgument(Strings::widen(arg)));
    }

    return line;
}

// A caller's own command line goes to CreateProcessW exactly as written, the
// way JUCE's ChildProcess::start(String) passes it, so cmd sees its own syntax
// (`a.bat && b.exe "x y"`) rather than CommandLineToArgvW escaping. The result
// is null-terminated and writable, as CreateProcessW requires.
std::wstring commandLineFor(const ProcessOptions& options)
{
    auto line = options.commandLine.empty()
                    ? buildCommandLine(options.executable, options.arguments)
                    : Strings::widen(options.commandLine);

    line.push_back(L'\0');
    return line;
}

std::wstring nameOf(const std::wstring& entry)
{
    auto equals = entry.find(L'=');
    return entry.substr(0, equals == std::wstring::npos ? entry.size() : equals);
}

std::wstring upper(std::wstring text)
{
    for (auto& c: text)
        c = (wchar_t) towupper((wint_t) c);
    return text;
}

bool isRemovedEntry(const std::wstring& entry, const Vector<std::string>& removed)
{
    auto key = upper(nameOf(entry));

    for (const auto& candidate: removed)
        if (upper(Strings::widen(candidate)) == key)
            return true;

    return false;
}

Vector<std::wstring>
    readEnvironmentEntriesWithout(const Vector<std::string>& removed)
{
    auto entries = Vector<std::wstring> {};
    auto existing = GetEnvironmentStringsW();

    if (existing == nullptr)
        return entries;

    for (auto p = existing; *p;)
    {
        auto entry = std::wstring {p};

        if (!isRemovedEntry(entry, removed))
            entries.push_back(entry);

        p += entry.size() + 1;
    }

    FreeEnvironmentStringsW(existing);
    return entries;
}

// The current process environment without the removed names, with the
// overrides merged on top (replaced by case-insensitive name, else appended).
Vector<std::wstring>
    collectEnvironmentEntries(const Vector<EnvironmentVariable>& overrides,
                              const Vector<std::string>& removed)
{
    auto entries = readEnvironmentEntriesWithout(removed);

    for (const auto& var: overrides)
    {
        auto combined = Strings::widen(var.name) + L"=" + Strings::widen(var.value);
        auto key = upper(Strings::widen(var.name));
        auto replaced = false;

        for (auto& entry: entries)
        {
            if (upper(nameOf(entry)) == key)
            {
                entry = combined;
                replaced = true;
                break;
            }
        }

        if (!replaced)
            entries.push_back(combined);
    }

    return entries;
}

// Windows needs the full environment block. Returns empty to mean "inherit
// unchanged".
std::wstring buildEnvironmentBlock(const Vector<EnvironmentVariable>& overrides,
                                   const Vector<std::string>& removed)
{
    if (overrides.empty() && removed.empty())
        return {};

    auto entries = collectEnvironmentEntries(overrides, removed);
    auto block = std::wstring {};

    for (const auto& entry: entries)
    {
        block.append(entry);
        block.push_back(L'\0');
    }

    block.push_back(L'\0');
    return block;
}

DWORD creationFlags(const ProcessOptions& options, const std::wstring& environment)
{
    DWORD flags = 0;

    if (!environment.empty())
        flags |= CREATE_UNICODE_ENVIRONMENT;

    if (options.noWindow)
        flags |= CREATE_NO_WINDOW;

    if (options.newProcessGroup)
        flags |= CREATE_NEW_PROCESS_GROUP;

    // Held until the job is assigned, so nothing it starts escapes the job.
    if (options.killDescendants)
        flags |= CREATE_SUSPENDED;

    return flags;
}

// GenerateConsoleCtrlEvent reaches the processes of one group attached to the
// caller's console, so the child must lead a group of its own and share that
// console: a noWindow child gets a console of its own, a detached one none. An
// id that leads no group can reach every process on the console, this one
// included, which is why a child without its own group is refused.
bool canReceiveConsoleBreak(const ProcessOptions& options)
{
    return options.newProcessGroup && !options.noWindow && !options.detached;
}

// The job is the child's and its descendants' alone: ending it ends them all.
// Without one (a job this process is in may refuse to nest one) the child runs
// on its own, and terminating it reaches it alone.
HANDLE startInJobOfItsOwn(const PROCESS_INFORMATION& info)
{
    auto job = CreateJobObjectW(nullptr, nullptr);

    if (job != nullptr && !AssignProcessToJobObject(job, info.hProcess))
    {
        CloseHandle(job);
        job = nullptr;
    }

    ResumeThread(info.hThread);
    return job;
}

// A copy of this process's own std handle, for a child to inherit: the inherit
// flag is then set on the copy, not on a handle a harness handed us. Null when
// this process has no such handle.
HANDLE duplicateOwnStdHandle(DWORD channel)
{
    auto original = GetStdHandle(channel);
    auto copy = HANDLE {nullptr};

    if (original != nullptr && original != INVALID_HANDLE_VALUE)
        DuplicateHandle(GetCurrentProcess(),
                        original,
                        GetCurrentProcess(),
                        &copy,
                        0,
                        FALSE,
                        DUPLICATE_SAME_ACCESS);

    return copy;
}

struct ChildStdHandles
{
    HANDLE input = nullptr;
    HANDLE output = nullptr;
    HANDLE error = nullptr;
};

std::vector<HANDLE> getDistinctHandles(const ChildStdHandles& handles)
{
    auto distinct = std::vector<HANDLE> {};

    for (auto handle: {handles.input, handles.output, handles.error})
        if (handle != nullptr
            && std::ranges::find(distinct, handle) == distinct.end())
            distinct.push_back(handle);

    return distinct;
}

// Passes exactly the child's std handles through PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
// so a Process started concurrently on another thread never inherits them.
bool createProcessWithStdHandles(const ProcessOptions& options,
                                 const ChildStdHandles& handles,
                                 PROCESS_INFORMATION& info)
{
    auto inherited = getDistinctHandles(handles);

    for (auto handle: inherited)
        SetHandleInformation(handle, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);

    auto attributeListSize = SIZE_T {0};
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeListSize);
    auto attributeListStorage = std::vector<char>(attributeListSize);
    auto attributeList =
        reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributeListStorage.data());

    if (!InitializeProcThreadAttributeList(attributeList, 1, 0, &attributeListSize))
        return false;

    const auto inheritsHandles = !inherited.empty();

    if (inheritsHandles)
        UpdateProcThreadAttribute(attributeList,
                                  0,
                                  PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                  inherited.data(),
                                  inherited.size() * sizeof(HANDLE),
                                  nullptr,
                                  nullptr);

    STARTUPINFOEXW startup {};
    startup.StartupInfo.cb = sizeof startup;
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = handles.input;
    startup.StartupInfo.hStdOutput = handles.output;
    startup.StartupInfo.hStdError = handles.error;
    startup.lpAttributeList = attributeList;

    auto commandLine = commandLineFor(options);
    auto workingDir = Strings::widen(options.workingDirectory);
    auto environment =
        buildEnvironmentBlock(options.environment, options.removedEnvironment);

    auto created = CreateProcessW(
        nullptr,
        commandLine.data(),
        nullptr,
        nullptr,
        inheritsHandles ? TRUE : FALSE,
        creationFlags(options, environment) | EXTENDED_STARTUPINFO_PRESENT,
        environment.empty() ? nullptr : (LPVOID) environment.data(),
        workingDir.empty() ? nullptr : workingDir.c_str(),
        &startup.StartupInfo,
        &info);

    DeleteProcThreadAttributeList(attributeList);
    return created != FALSE;
}
} // namespace

struct Process::Native
{
    explicit Native(ProcessOptions options)
        : detached(options.detached)
        , killsDescendants(options.killDescendants && !options.detached)
        , receivesConsoleBreak(canReceiveConsoleBreak(options))
        , onOutput(std::move(options.onOutput))
    {
        launch(std::move(options));
    }

    ~Native()
    {
        // A detached child is deliberately left running; just drop our handles.
        if (!detached && isStillOwedAnEnd())
            terminate();

        closeInput();
        joinReaders();
        closeHandles();
    }

    // A child waited for is done with. One that was not is ended, and with
    // killsDescendants so is what it started, even if the child itself has
    // exited: they may still hold the captured output open.
    bool isStillOwedAnEnd() const
    {
        return killsDescendants ? !waitedFor : isRunning();
    }

    bool launched() const { return processHandle != nullptr; }
    long id() const { return (long) processId; }

    bool isRunning() const
    {
        if (processHandle == nullptr)
            return false;

        return !reap(false);
    }

    int wait()
    {
        joinReaders();
        reap(true);
        waitedFor = true;
        return exitCode();
    }

    void terminate()
    {
        if (job != nullptr)
            TerminateJobObject(job, 1);
        else if (processHandle != nullptr)
            ::TerminateProcess(processHandle, 1);
    }

    void kill() { terminate(); }

    // Fails by itself when this process has no console to send it through.
    bool requestStop()
    {
        if (!receivesConsoleBreak || !isRunning())
            return false;

        return GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, processId) != FALSE;
    }

    bool writeToInput(const std::string& data)
    {
        if (inputWrite == nullptr)
            return false;

        auto total = 0;
        const auto size = (int) data.size();

        while (total < size)
        {
            auto chunk = (DWORD) std::min(size - total, 1 << 20);
            DWORD written = 0;

            if (!WriteFile(
                    inputWrite, data.data() + total, chunk, &written, nullptr))
                return false;

            total += (int) written;
        }

        return true;
    }

    void closeInput()
    {
        if (inputWrite != nullptr)
        {
            CloseHandle(inputWrite);
            inputWrite = nullptr;
        }
    }

    std::string output() const
    {
        auto lock = std::lock_guard {bufferMutex};
        return outBuffer;
    }

    std::string errorOutput() const
    {
        auto lock = std::lock_guard {bufferMutex};
        return errBuffer;
    }

private:
    void launch(ProcessOptions options)
    {
        // Detached children get no pipes: nobody would drain them, and a
        // full pipe would eventually block the child.
        if (detached)
        {
            launchDetached(options);
            return;
        }

        if (!options.captureOutput)
        {
            launchInheritingStdio(options);
            return;
        }

        HANDLE inRead = nullptr, inWrite = nullptr;
        HANDLE outRead = nullptr, outWrite = nullptr;

        if (!CreatePipe(&inRead, &inWrite, nullptr, 0))
            return;

        if (!CreatePipe(&outRead, &outWrite, nullptr, 0))
        {
            CloseHandle(inRead);
            CloseHandle(inWrite);
            return;
        }

        HANDLE errRead = nullptr;
        HANDLE childError = nullptr;

        if (!openChildError(options, outWrite, errRead, childError))
        {
            CloseHandle(inRead);
            CloseHandle(inWrite);
            CloseHandle(outRead);
            CloseHandle(outWrite);
            return;
        }

        PROCESS_INFORMATION info {};
        auto created = createProcessWithStdHandles(
            options, {inRead, outWrite, childError}, info);

        CloseHandle(inRead);
        CloseHandle(outWrite);

        if (childError != nullptr && !options.mergeErrorOutput)
            CloseHandle(childError);

        if (!created)
        {
            CloseHandle(inWrite);
            CloseHandle(outRead);

            if (errRead != nullptr)
                CloseHandle(errRead);

            return;
        }

        adopt(info);
        inputWrite = inWrite;

        outReader =
            std::thread([this, outRead] { drain(outRead, outBuffer, onOutput); });

        if (errRead != nullptr)
            errReader =
                std::thread([this, errRead] { drain(errRead, errBuffer, nullptr); });
    }

    // Where the child's stderr goes: the stdout pipe when merged, a copy of the
    // launcher's own stderr when inherited, else a pipe of its own whose read
    // end is errRead. False only when that pipe cannot be made.
    static bool openChildError(const ProcessOptions& options,
                               HANDLE outWrite,
                               HANDLE& errRead,
                               HANDLE& childError)
    {
        if (options.mergeErrorOutput)
        {
            childError = outWrite;
            return true;
        }

        if (options.inheritErrorOutput)
        {
            childError = duplicateOwnStdHandle(STD_ERROR_HANDLE);
            return true;
        }

        return CreatePipe(&errRead, &childError, nullptr, 0) != FALSE;
    }

    // No pipes: the child writes straight to the launcher's stdio, so a
    // long-running child's output streams instead of buffering unbounded.
    // The launcher's std handles are duplicated first, so the inherit flag is
    // set on our copies, not on the handles a harness handed us.
    void launchInheritingStdio(const ProcessOptions& options)
    {
        HANDLE handles[3] = {};
        const DWORD channels[3] = {
            STD_INPUT_HANDLE, STD_OUTPUT_HANDLE, STD_ERROR_HANDLE};

        for (auto i = 0; i < 3; ++i)
            handles[i] = duplicateOwnStdHandle(channels[i]);

        PROCESS_INFORMATION info {};
        auto created = createProcessWithStdHandles(
            options, {handles[0], handles[1], handles[2]}, info);

        for (auto handle: handles)
            if (handle != nullptr)
                CloseHandle(handle);

        if (!created)
            return;

        adopt(info);
    }

    void adopt(const PROCESS_INFORMATION& info)
    {
        processHandle = info.hProcess;
        threadHandle = info.hThread;
        processId = info.dwProcessId;

        if (killsDescendants)
            job = startInJobOfItsOwn(info);
    }

    void launchDetached(const ProcessOptions& options)
    {
        STARTUPINFOW startup {};
        startup.cb = sizeof startup;

        auto commandLine = commandLineFor(options);

        auto workingDir = Strings::widen(options.workingDirectory);
        auto environment =
            buildEnvironmentBlock(options.environment, options.removedEnvironment);

        // Suspended until it is marked, so its loop sees the mark.
        const auto flags = DETACHED_PROCESS | CREATE_SUSPENDED
                           | (environment.empty() ? 0 : CREATE_UNICODE_ENVIRONMENT);

        PROCESS_INFORMATION info {};
        auto createWithFlags = [&](DWORD creation)
        {
            return CreateProcessW(nullptr,
                                  commandLine.data(),
                                  nullptr,
                                  nullptr,
                                  FALSE,
                                  creation,
                                  environment.empty() ? nullptr
                                                      : (LPVOID) environment.data(),
                                  workingDir.empty() ? nullptr : workingDir.c_str(),
                                  &startup,
                                  &info);
        };

        // A job the launcher is in (Windows OpenSSH puts every session's
        // command in one that kills on close) would otherwise end the child
        // with the launcher; a job that forbids breakaway refuses the flag.
        auto created = createWithFlags(flags | CREATE_BREAKAWAY_FROM_JOB);

        if (!created && GetLastError() == ERROR_ACCESS_DENIED)
            created = createWithFlags(flags);

        if (!created)
            return;

        markAsDetachedChild(info.hProcess, info.dwProcessId);
        ResumeThread(info.hThread);

        processHandle = info.hProcess;
        threadHandle = info.hThread;
        processId = info.dwProcessId;
    }

    void drain(HANDLE handle,
               std::string& dest,
               const std::function<void(std::string_view)>& onChunk)
    {
        char buffer[4096];
        DWORD count = 0;

        while (ReadFile(handle, buffer, sizeof buffer, &count, nullptr) && count > 0)
        {
            if (onChunk)
                onChunk(std::string_view {buffer, (std::size_t) count});

            auto lock = std::lock_guard {bufferMutex};
            dest.append(buffer, count);
        }

        CloseHandle(handle);
    }

    void joinReaders()
    {
        if (outReader.joinable())
            outReader.join();

        if (errReader.joinable())
            errReader.join();
    }

    // The blocking wait holds no lock, so isRunning() and requestStop() on
    // other threads still answer while one thread waits; the status is then
    // collected under the lock. The handle stays open until the destructor, so
    // the wait stays valid while the other threads use it.
    bool reap(bool blocking) const
    {
        if (blocking && processHandle != nullptr)
            WaitForSingleObject(processHandle, INFINITE);

        auto lock = std::lock_guard {reapMutex};

        if (reaped)
            return true;

        if (processHandle == nullptr)
            return false;

        if (WaitForSingleObject(processHandle, 0) == WAIT_TIMEOUT)
            return false;

        DWORD code = 0;
        if (GetExitCodeProcess(processHandle, &code))
            exitStatus = code;

        reaped = true;
        return true;
    }

    int exitCode() const
    {
        auto lock = std::lock_guard {reapMutex};
        return reaped ? (int) exitStatus : -1;
    }

    void closeHandles()
    {
        if (job != nullptr)
        {
            CloseHandle(job);
            job = nullptr;
        }

        if (threadHandle != nullptr)
        {
            CloseHandle(threadHandle);
            threadHandle = nullptr;
        }

        if (processHandle != nullptr)
        {
            CloseHandle(processHandle);
            processHandle = nullptr;
        }
    }

    HANDLE processHandle = nullptr;
    HANDLE threadHandle = nullptr;
    HANDLE job = nullptr;
    DWORD processId = 0;
    const bool detached;
    const bool killsDescendants;
    const bool receivesConsoleBreak;
    const std::function<void(std::string_view)> onOutput;
    HANDLE inputWrite = nullptr;

    std::thread outReader;
    std::thread errReader;

    mutable std::mutex bufferMutex;
    std::string outBuffer;
    std::string errBuffer;

    mutable std::mutex reapMutex;
    mutable bool reaped = false;
    mutable DWORD exitStatus = 0;
    bool waitedFor = false;
};

Process::Process(ProcessOptions options)
    : impl(std::move(options))
{
}

Process::~Process() = default;

bool Process::launched() const
{
    return impl->launched();
}
bool Process::isRunning() const
{
    return impl->isRunning();
}
long Process::id() const
{
    return impl->id();
}

bool Process::writeToInput(const std::string& data)
{
    return impl->writeToInput(data);
}

void Process::closeInput()
{
    impl->closeInput();
}

int Process::wait()
{
    return impl->wait();
}
void Process::terminate()
{
    impl->terminate();
}
void Process::kill()
{
    impl->kill();
}
bool Process::requestStop()
{
    return impl->requestStop();
}

std::string Process::output() const
{
    return impl->output();
}
std::string Process::errorOutput() const
{
    return impl->errorOutput();
}

Vector<std::string>
    makeChildEnvironment(const Vector<EnvironmentVariable>& overrides,
                         const Vector<std::string>& removed)
{
    auto entries = Vector<std::string> {};

    for (const auto& entry: collectEnvironmentEntries(overrides, removed))
        entries.push_back(Strings::narrow(entry));

    return entries;
}
} // namespace eacp::Processes
