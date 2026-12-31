#include "Process.h"
#include "SpawnDirectory-Posix.h"
#include "../Threads/Mutex.h"
#include "../Threads/Thread.h"
#include "../Utils/Environment-Posix.h"
#include "../Utils/Logging.h"
#include "../Utils/Time.h"
#include "../Utils/UniqueFd.h"

#include <cerrno>
#include <csignal>
#include <cstdlib>

#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

namespace eacp::Processes
{
namespace
{
using SignalHandler = void (*)(int);

// Returns the handler SIGPIPE had before the first call.
SignalHandler ignoreSigPipeOnce()
{
    static const auto previousHandler = std::signal(SIGPIPE, SIG_IGN);
    return previousHandler;
}

void startWithDefaultSigPipe(posix_spawnattr_t& attr, short& spawnFlags)
{
    auto signals = sigset_t {};
    sigemptyset(&signals);
    sigaddset(&signals, SIGPIPE);

    posix_spawnattr_setsigdefault(&attr, &signals);
    spawnFlags |= POSIX_SPAWN_SETSIGDEF;
}

Vector<std::string> buildEnvironment(const Vector<EnvironmentVariable>& overrides)
{
    auto entries = copyEnvironmentEntries();

    for (const auto& var: overrides)
    {
        auto prefix = var.name + "=";
        auto replaced = false;

        for (auto& entry: entries)
            if (entry.starts_with(prefix))
            {
                entry = prefix + var.value;
                replaced = true;
                break;
            }

        if (!replaced)
            entries.push_back(prefix + var.value);
    }

    return entries;
}

bool startsInGroupOfItsOwn(const ProcessOptions& options)
{
    return (options.newProcessGroup || options.killDescendants) && !options.detached;
}

// The pointers borrow from `strings`, which must outlive them.
Vector<char*> toCArray(Vector<std::string>& strings)
{
    auto pointers = Vector<char*> {};

    for (auto& s: strings)
        pointers.push_back(s.data());

    pointers.push_back(nullptr);
    return pointers;
}
} // namespace

struct Process::Native
{
    explicit Native(ProcessOptions options)
        : detached(options.detached)
        , leadsItsOwnGroup(startsInGroupOfItsOwn(options))
        , killsDescendants(options.killDescendants && !options.detached)
        , onOutput(std::move(options.onOutput))
    {
        ignoreSigPipeOnce();

        if (detached)
            options.captureOutput = false;

        const auto isTimed = options.timeLimit && !detached;

        if (isTimed && options.captureOutput)
            stopReading.emplace();

        launch(options);

        if (isTimed)
            deadline.emplace(*options.timeLimit);
    }

    ~Native()
    {
        if (detached)
            return;

        if (isStillOwedAnEnd())
            kill();

        closeInput();
        joinReaders();
        reap(true);
    }

    bool isStillOwedAnEnd() const
    {
        return killsDescendants ? !waitedFor : isRunning();
    }

    bool launched() const { return pid > 0 || execFailed; }
    long id() const { return (long) pid; }

    bool isRunning() const
    {
        if (pid <= 0)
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

    void terminate() { end(SIGTERM); }

    void kill() { end(SIGKILL); }

    bool requestStop() { return sendSignal(SIGTERM); }

    bool sendSignal(int signal)
    {
        auto lock = Threads::ScopedLock {reapMutex};

        if (pid <= 0 || hasExited())
            return false;

        return ::kill(leadsItsOwnGroup ? -pid : pid, signal) == 0;
    }

    void end(int signal)
    {
        if (!killsDescendants)
        {
            if (pid > 0)
                ::kill(pid, signal);

            return;
        }

        auto lock = Threads::ScopedLock {reapMutex};

        if (pid > 0 && !reaped)
            ::kill(-pid, signal);
    }

    bool writeToInput(const std::string& data)
    {
        if (!inputFd)
            return false;

        auto total = 0;
        const auto size = (int) data.size();

        while (total < size)
        {
            auto written = Posix::retryOnEintr(
                [&]
                {
                    return ::write(inputFd.get(),
                                   data.data() + total,
                                   (std::size_t) (size - total));
                });

            if (written < 0)
                return false;

            total += (int) written;
        }

        return true;
    }

    void closeInput() { inputFd.reset(); }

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
        return readersFinishInTime()
               && Time::waitUntil([this] { return !isRunning(); },
                                  deadline->remaining(),
                                  Time::MS {1});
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
            stopReading->signal();
    }

    static Vector<std::string> argumentsFor(const ProcessOptions& options)
    {
        if (!options.commandLine.empty())
            return tokeniseCommandLine(options.commandLine);

        auto argStrings = Vector<std::string> {options.executable};
        for (const auto& arg: options.arguments)
            argStrings.push_back(arg);

        return argStrings;
    }

    void launch(const ProcessOptions& options)
    {
        auto argStrings = argumentsFor(options);

        if (!options.commandLine.empty()
            && (argStrings.empty() || argStrings.front().empty()))
        {
            LOG("Process: nothing to run in command line '",
                options.commandLine,
                "'");
            return;
        }

        const auto executable = argStrings.front();
        auto envStrings = buildEnvironment(options.environment);

        auto argv = toCArray(argStrings);
        auto envp = toCArray(envStrings);

        auto in = Posix::FdPipe {};
        auto out = Posix::FdPipe {};
        auto err = Posix::FdPipe {};

        const auto merge = options.mergeErrorOutput;

        if (options.captureOutput && !createPipes(in, out, err, !merge))
            return;

        if (stopReading && !stopReading->isValid())
            return;

        auto actions = posix_spawn_file_actions_t {};
        posix_spawn_file_actions_init(&actions);

        if (options.captureOutput)
        {
            const auto errWriteEnd = merge ? out.writeEnd.get() : err.writeEnd.get();

            posix_spawn_file_actions_adddup2(
                &actions, in.readEnd.get(), STDIN_FILENO);
            posix_spawn_file_actions_adddup2(
                &actions, out.writeEnd.get(), STDOUT_FILENO);
            posix_spawn_file_actions_adddup2(&actions, errWriteEnd, STDERR_FILENO);
        }

        if (!options.workingDirectory.empty()
            && !addSpawnWorkingDirectory(actions, options.workingDirectory))
        {
            LOG("Process: cannot start ",
                executable,
                " in ",
                options.workingDirectory);
            posix_spawn_file_actions_destroy(&actions);
            return;
        }

        auto attr = posix_spawnattr_t {};
        posix_spawnattr_init(&attr);

        setSpawnFlags(attr, actions, options);

        auto result = posix_spawnp(
            &pid, executable.c_str(), &actions, &attr, argv.data(), envp.data());

        posix_spawnattr_destroy(&attr);
        posix_spawn_file_actions_destroy(&actions);

        if (result != 0)
        {
            pid = -1;
            execFailed = true;
            return;
        }

        if (options.captureOutput)
            adoptPipes(in, out, err);
    }

    static void setSpawnFlags(posix_spawnattr_t& attr,
                              [[maybe_unused]] posix_spawn_file_actions_t& actions,
                              const ProcessOptions& options)
    {
        auto spawnFlags = short {0};

#if defined(__APPLE__)
        spawnFlags |= POSIX_SPAWN_CLOEXEC_DEFAULT;

        if (!options.captureOutput)
        {
            for (auto fd: {STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO})
                posix_spawn_file_actions_addinherit_np(&actions, fd);
        }
#endif

#if defined(POSIX_SPAWN_SETSID)
        if (options.detached)
            spawnFlags |= POSIX_SPAWN_SETSID;
#endif

        if (startsInGroupOfItsOwn(options))
        {
            spawnFlags |= POSIX_SPAWN_SETPGROUP;
            posix_spawnattr_setpgroup(&attr, 0);
        }

        const auto sigPipeWasAlreadyIgnored = ignoreSigPipeOnce() == SIG_IGN;

        if (!sigPipeWasAlreadyIgnored)
            startWithDefaultSigPipe(attr, spawnFlags);

        posix_spawnattr_setflags(&attr, spawnFlags);
    }

    static bool createPipes(Posix::FdPipe& in,
                            Posix::FdPipe& out,
                            Posix::FdPipe& err,
                            bool separateErr)
    {
        in = Posix::openCloseOnExecPipe();

        if (!in.isValid())
            return false;

        out = Posix::openCloseOnExecPipe();

        if (!out.isValid())
            return false;

        if (separateErr)
            err = Posix::openCloseOnExecPipe();

        return !separateErr || err.isValid();
    }

    void adoptPipes(Posix::FdPipe& in, Posix::FdPipe& out, Posix::FdPipe& err)
    {
        in.readEnd.reset();
        out.writeEnd.reset();
        inputFd = std::move(in.writeEnd);
        activeReaders = err.readEnd ? 2 : 1;

        outReader.start([this, fd = out.readEnd.release()]
                        { drain(Posix::UniqueFd {fd}, outBuffer, onOutput); });

        if (err.readEnd)
        {
            err.writeEnd.reset();
            errReader.start([this, fd = err.readEnd.release()]
                            { drain(Posix::UniqueFd {fd}, errBuffer, nullptr); });
        }
    }

    void drain(Posix::UniqueFd fd,
               std::string& dest,
               const std::function<void(std::string_view)>& onChunk)
    {
        char buffer[4096];

        while (waitForData(fd.get()))
        {
            auto count = Posix::retryOnEintr(
                [&] { return ::read(fd.get(), buffer, sizeof buffer); });

            if (count <= 0)
                break;

            if (onChunk)
                onChunk(std::string_view {buffer, (std::size_t) count});

            auto lock = Threads::ScopedLock {bufferMutex};
            dest.append(buffer, (std::size_t) count);
        }

        auto lock = Threads::ScopedLock {bufferMutex};
        --activeReaders;
        readerFinished.notifyAll();
    }

    // False once the time limit has stopped the readers.
    bool waitForData(int fd) const
    {
        if (!stopReading)
            return true;

        pollfd watched[] = {{fd, POLLIN, 0}, {stopReading->readFd(), POLLIN, 0}};
        auto ready = Posix::retryOnEintr([&] { return ::poll(watched, 2, -1); });
        return ready > 0 && watched[1].revents == 0;
    }

    void joinReaders()
    {
        outReader.join();
        errReader.join();
    }

    bool reap(bool blocking) const
    {
        if (pid <= 0)
            return false;

        if (!blocking)
        {
            auto lock = Threads::ScopedLock {reapMutex};
            return hasExited();
        }

        for (;;)
        {
            {
                auto lock = Threads::ScopedLock {reapMutex};

                if (reapIfExited(WNOHANG))
                    return true;
            }

            if (!waitUntilExited())
                Time::sleep(Time::MS {10});
        }
    }

    bool waitUntilExited() const
    {
        auto info = siginfo_t {};
        auto waitForExit = [&]
        { return waitid(P_PID, (id_t) pid, &info, WEXITED | WNOWAIT); };

        return Posix::retryOnEintr(waitForExit) == 0;
    }

    // Needs reapMutex held.
    bool hasExited() const
    {
        if (!killsDescendants || reaped)
            return reapIfExited(WNOHANG);

        auto info = siginfo_t {};
        auto options = WEXITED | WNOHANG | WNOWAIT;
        auto result = Posix::retryOnEintr(
            [&] { return waitid(P_PID, (id_t) pid, &info, options); });

        if (result != 0)
            return reapIfExited(WNOHANG);

        return info.si_pid != 0;
    }

    // Needs reapMutex held.
    bool reapIfExited(int waitOptions) const
    {
        if (reaped)
            return true;

        if (pid <= 0)
            return false;

        int status = 0;
        auto result =
            Posix::retryOnEintr([&] { return waitpid(pid, &status, waitOptions); });

        if (result == 0)
            return false;

        if (result > 0)
            exitStatus = status;

        reaped = true;
        return true;
    }

    int exitCode() const
    {
        if (execFailed)
            return 127;

        auto lock = Threads::ScopedLock {reapMutex};

        if (!reaped)
            return -1;

        if (WIFEXITED(exitStatus))
            return WEXITSTATUS(exitStatus);

        if (WIFSIGNALED(exitStatus))
            return 128 + WTERMSIG(exitStatus);

        return -1;
    }

    pid_t pid = -1;
    bool execFailed = false;
    const bool detached;
    const bool leadsItsOwnGroup;
    const bool killsDescendants;
    const std::function<void(std::string_view)> onOutput;
    Posix::UniqueFd inputFd;

    std::optional<Time::Deadline> deadline;
    std::optional<Posix::WakePipe> stopReading;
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
    mutable int exitStatus = 0;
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
