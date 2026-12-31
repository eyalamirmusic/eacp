#include "Process.h"
#include <algorithm>

#include "../Threads/Mutex.h"
#include "../Threads/Thread.h"
#include "../Utils/Strings.h"
#include "../Utils/Time.h"
#include "../Utils/UniqueHandle-Windows.h"

#include <atomic>
#include <cwctype>
#include <vector>

namespace eacp::Processes
{
namespace
{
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

// Empty means the child inherits this process's environment unchanged.
std::wstring buildEnvironmentBlock(const Vector<EnvironmentVariable>& overrides)
{
    if (overrides.empty())
        return {};

    auto entries = Vector<std::wstring> {};

    if (auto existing = GetEnvironmentStringsW())
    {
        for (auto p = existing; *p;)
        {
            auto entry = std::wstring {p};
            entries.push_back(entry);
            p += entry.size() + 1;
        }

        FreeEnvironmentStringsW(existing);
    }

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

    if (options.killDescendants)
        flags |= CREATE_SUSPENDED;

    return flags;
}

bool canReceiveConsoleBreak(const ProcessOptions& options)
{
    return options.newProcessGroup && !options.noWindow && !options.detached;
}

// Null when this process's own job refuses to nest one.
Windows::UniqueHandle startInJobOfItsOwn(const PROCESS_INFORMATION& info)
{
    auto job = Windows::UniqueHandle {CreateJobObjectW(nullptr, nullptr)};

    if (job && !AssignProcessToJobObject(job.get(), info.hProcess))
        job.reset();

    ResumeThread(info.hThread);
    return job;
}

bool createBlockingPipe(Windows::UniqueHandle& readEnd,
                        Windows::UniqueHandle& writeEnd)
{
    return CreatePipe(readEnd.put(), writeEnd.put(), nullptr, 0) != FALSE;
}

std::wstring uniquePipeName()
{
    static auto pipesCreated = std::atomic<std::uint64_t> {0};

    return L"\\\\.\\pipe\\eacp-process-" + std::to_wstring(GetCurrentProcessId())
           + L"-" + std::to_wstring(++pipesCreated);
}

// Reads need an OVERLAPPED; the write end is an ordinary blocking handle.
bool createOverlappedReadPipe(Windows::UniqueHandle& readEnd,
                              Windows::UniqueHandle& writeEnd)
{
    constexpr auto bufferSize = DWORD {64 * 1024};
    const auto name = uniquePipeName();

    readEnd.reset(CreateNamedPipeW(
        name.c_str(),
        PIPE_ACCESS_INBOUND | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
        1,
        bufferSize,
        bufferSize,
        0,
        nullptr));

    if (!readEnd)
        return false;

    writeEnd.reset(CreateFileW(name.c_str(),
                               GENERIC_WRITE | FILE_READ_ATTRIBUTES,
                               0,
                               nullptr,
                               OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL,
                               nullptr));
    return writeEnd.isValid();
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
    auto environment = buildEnvironmentBlock(options.environment);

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
        const auto timeLimit = detached ? std::nullopt : options.timeLimit;

        if (timeLimit && options.captureOutput)
            stopReading.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));

        launch(std::move(options));

        if (timeLimit)
            deadline.emplace(*timeLimit);
    }

    ~Native()
    {
        if (!detached && isStillOwedAnEnd())
            terminate();

        closeInput();
        joinReaders();
    }

    bool isStillOwedAnEnd() const
    {
        return killsDescendants ? !waitedFor : isRunning();
    }

    bool launched() const { return processHandle.isValid(); }
    long id() const { return (long) processId; }

    bool isRunning() const
    {
        if (!processHandle)
            return false;

        return !reap(false);
    }

    int wait()
    {
        if (deadline && !finishesInTime())
            endAtTimeLimit();

        joinReaders();
        reap(true);
        waitedFor = true;
        return exitCode();
    }

    bool timedOut() const { return reachedTimeLimit; }

    void terminate()
    {
        if (job)
            TerminateJobObject(job.get(), 1);
        else if (processHandle)
            ::TerminateProcess(processHandle.get(), 1);
    }

    void kill() { terminate(); }

    bool requestStop()
    {
        if (!receivesConsoleBreak || !isRunning())
            return false;

        return GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, processId) != FALSE;
    }

    bool sendSignal(int) { return false; }

    bool writeToInput(const std::string& data)
    {
        if (!inputWrite)
            return false;

        auto total = 0;
        const auto size = (int) data.size();

        while (total < size)
        {
            auto chunk = (DWORD) std::min(size - total, 1 << 20);
            DWORD written = 0;

            if (!WriteFile(
                    inputWrite.get(), data.data() + total, chunk, &written, nullptr))
                return false;

            total += (int) written;
        }

        return true;
    }

    void closeInput() { inputWrite.reset(); }

    std::string output() const
    {
        auto lock = Threads::ScopedLock {bufferMutex};
        return outBuffer;
    }

    std::string errorOutput() const
    {
        auto lock = Threads::ScopedLock {bufferMutex};
        return errBuffer;
    }

private:
    bool finishesInTime()
    {
        if (!readersFinishInTime())
            return false;

        if (!processHandle)
            return true;

        constexpr auto longestWait = std::int64_t {INFINITE - 1};
        const auto timeLeft = std::min(deadline->remaining().count, longestWait);

        return WaitForSingleObject(processHandle.get(), (DWORD) timeLeft)
               != WAIT_TIMEOUT;
    }

    bool readersFinishInTime()
    {
        auto lock = Threads::ScopedLock {bufferMutex};
        return readerFinished.waitFor(
            lock, deadline->remaining(), [this] { return activeReaders == 0; });
    }

    void endAtTimeLimit()
    {
        reachedTimeLimit = true;

        if (isStillOwedAnEnd())
            kill();

        if (stopReading)
            SetEvent(stopReading.get());
    }

    void launch(ProcessOptions options)
    {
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

        auto inRead = Windows::UniqueHandle {}, inWrite = Windows::UniqueHandle {};
        auto outRead = Windows::UniqueHandle {}, outWrite = Windows::UniqueHandle {};
        auto errRead = Windows::UniqueHandle {}, errWrite = Windows::UniqueHandle {};

        if (!CreatePipe(inRead.put(), inWrite.put(), nullptr, 0))
            return;

        if (options.timeLimit && !stopReading)
            return;

        const auto createOutputPipe =
            stopReading ? createOverlappedReadPipe : createBlockingPipe;

        if (!createOutputPipe(outRead, outWrite))
            return;

        const auto merge = options.mergeErrorOutput;

        if (!merge && !createOutputPipe(errRead, errWrite))
            return;

        PROCESS_INFORMATION info {};
        auto created = createProcessWithStdHandles(
            options,
            {inRead.get(), outWrite.get(), merge ? outWrite.get() : errWrite.get()},
            info);

        inRead.reset();
        outWrite.reset();
        errWrite.reset();

        if (!created)
            return;

        adopt(info);
        inputWrite = std::move(inWrite);
        activeReaders = errRead ? 2 : 1;

        outReader.start([this, pipe = outRead.release()]
                        { drain(pipe, outBuffer, onOutput); });

        if (errRead)
            errReader.start([this, pipe = errRead.release()]
                            { drain(pipe, errBuffer, nullptr); });
    }

    void launchInheritingStdio(const ProcessOptions& options)
    {
        Windows::UniqueHandle handles[3];
        const DWORD channels[3] = {
            STD_INPUT_HANDLE, STD_OUTPUT_HANDLE, STD_ERROR_HANDLE};

        for (auto i = 0; i < 3; ++i)
        {
            auto original = GetStdHandle(channels[i]);

            if (Windows::UniqueHandle::isValidHandle(original))
                DuplicateHandle(GetCurrentProcess(),
                                original,
                                GetCurrentProcess(),
                                handles[i].put(),
                                0,
                                FALSE,
                                DUPLICATE_SAME_ACCESS);
        }

        PROCESS_INFORMATION info {};
        auto created = createProcessWithStdHandles(
            options, {handles[0].get(), handles[1].get(), handles[2].get()}, info);

        for (auto& handle: handles)
            handle.reset();

        if (!created)
            return;

        adopt(info);
    }

    void adopt(const PROCESS_INFORMATION& info)
    {
        processHandle.reset(info.hProcess);
        threadHandle.reset(info.hThread);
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
        auto environment = buildEnvironmentBlock(options.environment);

        PROCESS_INFORMATION info {};
        auto created = CreateProcessW(
            nullptr,
            commandLine.data(),
            nullptr,
            nullptr,
            FALSE,
            DETACHED_PROCESS
                | (environment.empty() ? 0 : CREATE_UNICODE_ENVIRONMENT),
            environment.empty() ? nullptr : (LPVOID) environment.data(),
            workingDir.empty() ? nullptr : workingDir.c_str(),
            &startup,
            &info);

        if (!created)
            return;

        processHandle.reset(info.hProcess);
        threadHandle.reset(info.hThread);
        processId = info.dwProcessId;
    }

    void drain(HANDLE handle,
               std::string& dest,
               const std::function<void(std::string_view)>& onChunk)
    {
        const auto pipe = Windows::UniqueHandle {handle};
        char buffer[4096];

        while (auto count = readChunk(pipe.get(), buffer, sizeof buffer))
        {
            if (onChunk)
                onChunk(std::string_view {buffer, (std::size_t) count});

            auto lock = Threads::ScopedLock {bufferMutex};
            dest.append(buffer, count);
        }

        auto lock = Threads::ScopedLock {bufferMutex};
        --activeReaders;
        readerFinished.notifyAll();
    }

    // 0 at the end of the output, or once the time limit has stopped the readers.
    DWORD readChunk(HANDLE pipe, char* buffer, DWORD size) const
    {
        DWORD count = 0;

        if (!stopReading)
            return ReadFile(pipe, buffer, size, &count, nullptr) ? count : 0;

        if (WaitForSingleObject(stopReading.get(), 0) != WAIT_TIMEOUT)
            return 0;

        const auto readFinished =
            Windows::UniqueHandle {CreateEventW(nullptr, TRUE, FALSE, nullptr)};

        if (!readFinished)
            return 0;

        OVERLAPPED request {};
        request.hEvent = readFinished.get();

        if (!ReadFile(pipe, buffer, size, nullptr, &request)
            && GetLastError() != ERROR_IO_PENDING)
            return 0;

        const HANDLE events[] = {readFinished.get(), stopReading.get()};

        if (WaitForMultipleObjects(2, events, FALSE, INFINITE) != WAIT_OBJECT_0)
            CancelIoEx(pipe, &request);

        return GetOverlappedResult(pipe, &request, &count, TRUE) ? count : 0;
    }

    void joinReaders()
    {
        outReader.join();
        errReader.join();
    }

    bool reap(bool blocking) const
    {
        if (blocking && processHandle)
            WaitForSingleObject(processHandle.get(), INFINITE);

        auto lock = Threads::ScopedLock {reapMutex};

        if (reaped)
            return true;

        if (!processHandle)
            return false;

        if (WaitForSingleObject(processHandle.get(), 0) == WAIT_TIMEOUT)
            return false;

        DWORD code = 0;
        if (GetExitCodeProcess(processHandle.get(), &code))
            exitStatus = code;

        reaped = true;
        return true;
    }

    int exitCode() const
    {
        auto lock = Threads::ScopedLock {reapMutex};
        return reaped ? (int) exitStatus : -1;
    }

    // Declared in the reverse of the order they close: job, thread, process.
    Windows::UniqueHandle processHandle;
    Windows::UniqueHandle threadHandle;
    Windows::UniqueHandle job;
    DWORD processId = 0;
    const bool detached;
    const bool killsDescendants;
    const bool receivesConsoleBreak;
    const std::function<void(std::string_view)> onOutput;
    Windows::UniqueHandle inputWrite;

    std::optional<Time::Deadline> deadline;
    Windows::UniqueHandle stopReading;
    bool reachedTimeLimit = false;

    Threads::Thread outReader {{.name = "Process Stdout"}};
    Threads::Thread errReader {{.name = "Process Stderr"}};

    mutable Threads::Mutex bufferMutex;
    Threads::ConditionVariable readerFinished;
    int activeReaders = 0;
    std::string outBuffer;
    std::string errBuffer;

    mutable Threads::Mutex reapMutex;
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
bool Process::timedOut() const
{
    return impl->timedOut();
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
bool Process::sendSignal(int signal)
{
    return impl->sendSignal(signal);
}

std::string Process::output() const
{
    return impl->output();
}
std::string Process::errorOutput() const
{
    return impl->errorOutput();
}
} // namespace eacp::Processes
